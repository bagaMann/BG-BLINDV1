import * as m from 'zigbee-herdsman-converters/lib/modernExtend';
import {presets as e, access as ea} from 'zigbee-herdsman-converters/lib/exposes';
import logging from 'zigbee-herdsman-converters/lib/logger';

const cluster = 'closuresWindowCovering';
const numbers = {
    poll_interval: [0xf100, 100, 5000, 'ms', 'Idle parent poll interval'],
    poll_interval_moving: [0xf101, 50, 1000, 'ms', 'Fast parent poll interval'],
    fast_poll_timeout: [0xf102, 0, 120, 's', 'Fast poll time after stopping'],
};
const options = {
    reverse_direction: [0xf110, ['forward', 'back'], 'Change the motor direction'],
    cover_limit: [0xf111, ['set_up', 'set_down', 'delete_up', 'delete_down', 'delete_both'], 'Change or erase travel limits. Use only during calibration.'],
    click_control: [0xf112, ['up', 'down'], 'Move the motor one step'],
};
const motorStates = ['stopped', 'opening', 'closing', 'unknown'];
// Device-local names for the reportable extensions of Window Covering.
// The firmware uses ordinary ZCL frames without a manufacturer code.
const reports = {
    uart_ready: {name: 'uartReady', ID: 0xf104, type: 0x10, report: true},
    motor_fault: {name: 'motorFault', ID: 0xf105, type: 0x10, report: true},
    reverse_direction: {name: 'reverseDirection', ID: 0xf106, type: 0x30, report: true},
    motor_state: {name: 'motorState', ID: 0xf107, type: 0x30, report: true},
};
const reads = {
    ...Object.fromEntries(Object.entries(numbers).map(([k, [id]]) => [k, id])),
    power_saving: 0xf103,
    ...Object.fromEntries(Object.entries(reports).map(([key, attr]) => [key, attr.ID])),
    live_position: 0xf108,
};
const fromSettings = {
    cluster, type: ['attributeReport', 'readResponse'],
    convert: (_model, msg) => {
        const out = {};
        for (const [k, id] of Object.entries(reads)) {
            const v = msg.data[reports[k]?.name ?? id] ?? msg.data[id];
            if (v == null) continue;
            if (k in numbers) out[k] = v;
            else if (k === 'motor_state') out[k] = motorStates[v] ?? 'unknown';
            else if (v === 1 || v === 0 || typeof v === 'boolean') {
                if (k === 'reverse_direction') out[k] = options[k][1][Number(v)];
                else out[k] = k === 'power_saving' || k === 'live_position' ? (v ? 'ON' : 'OFF') : Boolean(v);
            }
        }
        return out;
    },
};
const getSetting = {
    key: Object.keys(reads),
    convertGet: async (entity, key) => {await entity.read(cluster, [reads[key]]);},
};
const setSetting = {
    key: [...Object.keys(numbers), 'power_saving', 'live_position', ...Object.keys(options)],
    convertSet: async (entity, key, value) => {
        if (key in options) {
            const [id, values] = options[key];
            const index = values.indexOf(value);
            if (index < 0) throw new RangeError(key);
            await entity.write(cluster, {[id]: {value: index, type: 0x30}});
            return;
        }
        if (key === 'power_saving' || key === 'live_position') {
            if (value !== 'ON' && value !== 'OFF') throw new RangeError(key);
            await entity.write(cluster, {[reads[key]]: {value: Number(value === 'ON'), type: 0x10}});
        } else {
            const [id, min, max] = numbers[key];
            if (!Number.isInteger(value) || value < min || value > max) throw new RangeError(key);
            await entity.write(cluster, {[id]: {value, type: 0x21}});
        }
        return {state: {[key]: value}};
    },
};

// A reused module may still have the sensor firmware's outgoing bindings.
async function removeSensorBinds(ep, coordinator) {
    for (const id of [0x0400, 0x0406]) {
        if (ep.supportsInputCluster(id) || ep.supportsOutputCluster(id) || !ep.hasBind(id, coordinator)) continue;
        try {
            // Herdsman 11.2 indexes the resolved list when removing a stored bind.
            if (ep.binds.length !== ep.toDatabaseRecord().binds.length) throw new Error('Unresolved binding targets');
            await ep.unbind(id, coordinator);
        } catch (error) {
            logging.logger.warning(`${ep.deviceIeeeAddress}/1 legacy unbind 0x${id.toString(16).padStart(4, '0')}: ${error.message}`, 'zhc:bg-blindv1');
        }
    }
}

// One converter per key so Zigbee2MQTT can find both get and set.
const rw = {...getSetting, ...setSetting, key: setSetting.key.filter(k => k in reads)};
export default {
    zigbeeModel: ['BG-BLINDV1'], model: 'BG-BLINDV1', vendor: 'bagaMann',
    description: 'Zemismart ZM16EL-03/33 with ZT3L', ota: true,
    meta: {coverPositionTiltDisableReport: true},
    extend: [
        m.deviceAddCustomCluster(cluster, {
            name: cluster, ID: 0x0102,
            attributes: Object.fromEntries(Object.values(reports).map(attr => [attr.name, attr])),
            commands: {}, commandsResponse: {},
        }),
        m.windowCovering({controls: ['lift']}),
        m.battery({percentageReportingConfig: {min: 60, max: 14400, change: 2}}),
    ],
    fromZigbee: [fromSettings],
    toZigbee: [rw, {...getSetting, key: ['uart_ready','motor_fault','motor_state']}, {...setSetting, key: ['cover_limit','click_control']}],
    exposes: [
        e.enum('motor_state', ea.STATE_GET, motorStates).withDescription('Travel inferred from commands and MCU feedback (firmware 1.0.03+)'),
        e.binary('live_position', ea.ALL, 'ON', 'OFF').withCategory('config').withDescription('Request measured position over UART during travel (firmware 1.0.03+)'),
        ...Object.entries(numbers).map(([name, [, lo, hi, unit, desc]]) =>
            e.numeric(name, ea.ALL).withUnit(unit).withValueMin(lo).withValueMax(hi).withValueStep(1).withCategory('config').withDescription(desc)),
        e.binary('power_saving', ea.ALL, 'ON', 'OFF').withCategory('config').withDescription('Allow CPU suspend between polls'),
        e.binary('uart_ready', ea.STATE_GET, true, false).withCategory('diagnostic').withDescription('Motor MCU identification received since boot'),
        e.binary('motor_fault', ea.STATE_GET, true, false).withCategory('diagnostic').withDescription('Fault reported by the motor MCU'),
        ...Object.entries(options).map(([k, [, vals, desc]]) =>
            e.enum(k, k === 'reverse_direction' ? ea.ALL : ea.SET, vals).withDescription(desc)),
    ],
    configure: async (device, coordinatorEndpoint) => {
        const ep = device.getEndpoint(1);
        // A cached softwareBuildID can still refer to the pre-OTA image.
        const {swBuildId} = await ep.read('genBasic', ['swBuildId']);
        const legacy = swBuildId === '1.0.01' || swBuildId === '1.0.02';
        await ep.bind(cluster, coordinatorEndpoint);
        // This Telink SDK miscounts records following a discrete attribute.
        for (const {ID, type} of Object.values(reports)) {
            if (legacy && ID === reads.motor_state) continue;
            // Report motion transitions immediately without periodic idle traffic.
            const motion = ID === reads.motor_state;
            await ep.configureReporting(cluster, [{
                attribute: {ID, type}, minimumReportInterval: motion ? 0 : 1,
                maximumReportInterval: motion ? 0 : 14400, reportableChange: 0,
            }]);
        }
        await ep.read(cluster, Object.values(reads).filter(id => !legacy || id < reads.motor_state));
        await removeSensorBinds(ep, coordinatorEndpoint);
    },
};
