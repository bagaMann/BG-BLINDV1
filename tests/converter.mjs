import assert from 'node:assert/strict';
import {prepareDefinition} from 'zigbee-herdsman-converters';
import {setLogger} from 'zigbee-herdsman-converters/lib/logger';
import {Zdo} from 'zigbee-herdsman';
import {Device} from 'zigbee-herdsman/dist/controller/model/device.js';
import {Endpoint} from 'zigbee-herdsman/dist/controller/model/endpoint.js';
import {Entity} from 'zigbee-herdsman/dist/controller/model/entity.js';
import d from '../zigbee2mqtt/BG-BLINDV1.mjs';
const model = prepareDefinition(d);
const entity = {ID: 1, command: async (...a) => sent.push(a), write: async (...a) => sent.push(a), read: async (...a) => sent.push(a)};
const sent = [];
const meta = {mapped: model, options: {}, device: {ieeeAddr: '0x00124b0000001234'}};
const tz = k => model.toZigbee.find(c => c.key.includes(k));
const set = (k,v) => tz(k).convertSet(entity,k,v,meta);
for (const [state,cmd] of [['OPEN','upOpen'],['CLOSE','downClose'],['STOP','stop']]) {
    await set('state',state);
    assert.deepEqual(sent.pop().slice(0,2),['closuresWindowCovering',cmd]);
}
assert.equal(await set('position',25),undefined);
assert.deepEqual(sent.pop().slice(0,3),['closuresWindowCovering','goToLiftPercentage',{percentageliftvalue:75}]);
await set('poll_interval',250);
assert.deepEqual(sent.pop()[1][0xf100],{type:0x21,value:250});
await assert.rejects(set('poll_interval',0));
await set('reverse_direction','back');
assert.equal(sent.pop()[1][0xf110].value,1);
await tz('reverse_direction').convertGet(entity,'reverse_direction',meta);
assert.deepEqual(sent.pop()[1],[0xf106]);
const out = {};
for(const c of model.fromZigbee.filter(c=>c.cluster==='closuresWindowCovering' && c.type.includes('readResponse'))) {
    Object.assign(out,c.convert(model,{endpoint:entity,device:meta.device,data:{currentPositionLiftPercentage:75,0xf105:255,0xf104:1,0xf100:250}},()=>{}, {}, meta));
}
assert.deepEqual(out,{position:25,state:'OPEN',uart_ready:true,poll_interval:250});
console.log('PASS: converter, position, state, settings, invalid and unknown values');

// Exercise herdsman's real ZCL serialization and unbind bookkeeping without a radio.
const devices = new Map();
function makeEndpoint(n) {
    const ieeeAddr = '0x' + String(n).padStart(16, '0');
    const ep = Endpoint.create(1,260,514,[0,1,0x102],[0x19],n,ieeeAddr);
    devices.set(ieeeAddr, {ieeeAddr, customClusters:{}, endpoints:[ep], getEndpoint:id=>id===1?ep:undefined, save(){}});
    return ep;
}
const coordinator = makeEndpoint(0), blind = makeEndpoint(1), other = makeEndpoint(2);
const unbound = [], records = [];
let rejectUnbind = false;
Device.byIeeeAddr = addr => devices.get(addr);
Entity.injectAdapter({
    hasZdoMessageOverhead:false,
    async sendZdo(source, nwk, cmd, payload) {
        assert.equal(source, blind.deviceIeeeAddress);
        if (cmd === Zdo.ClusterId.BIND_REQUEST) return [Zdo.Status.SUCCESS];
        assert.equal(cmd, Zdo.ClusterId.UNBIND_REQUEST);
        assert.equal(payload[8], 1);
        assert.equal(payload[11], 3);
        assert.equal(payload.readBigUInt64LE(12), 0n);
        assert.equal(payload[20], 1);
        const id = payload.readUInt16LE(9);
        unbound.push(id);
        if (rejectUnbind) return [Zdo.Status.NOT_SUPPORTED];
        return [id === 0x400 ? Zdo.Status.NO_ENTRY : Zdo.Status.SUCCESS];
    },
});
blind.sendRequest = async frame => {
    const bytes = frame.toBuffer();
    if (bytes[2] === 6) records.push(bytes.subarray(3).toString('hex'));
};
blind.addBinding(0x0400, other);
blind.addBinding(0x0400, coordinator);
blind.addBinding(0x0406, coordinator);
other.addBinding(0x0102, blind);
for (let i=0; i<2; ++i) {
    await model.configure(blind.getDevice(), coordinator, model);
    assert.deepEqual(unbound, [0x0400,0x0406]);
    assert(blind.hasBind(0x0400, other) && other.hasBind(0x0102, blind));
    assert(blind.hasBind(0x0102, coordinator) && blind.hasBind(1, coordinator));
    assert(!blind.hasBind(0x0400, coordinator) && !blind.hasBind(0x0406, coordinator));
    assert.deepEqual(records.filter(hex => hex.slice(4,6)==='f1'), ['0004f11001004038','0005f11001004038','0006f13001004038']);
    records.length = 0;
}
const warnings = [];
setLogger({debug(){}, info(){}, warning:msg=>warnings.push(msg), error:msg=>assert.fail(msg)});
rejectUnbind = true;
blind.addBinding(0x0406, coordinator);
await model.configure(blind.getDevice(), coordinator, model);
assert(blind.hasBind(0x0406, coordinator));
assert(warnings.some(msg => /legacy unbind 0x0406.*NOT_SUPPORTED/.test(msg)));
console.log('PASS: repeated Reconfigure, discrete reports, targeted unbind, NO_ENTRY, NOT_SUPPORTED and preserved binds');
