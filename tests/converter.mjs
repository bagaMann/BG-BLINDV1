import assert from 'node:assert/strict';
import {prepareDefinition} from 'zigbee-herdsman-converters';
import {setLogger} from 'zigbee-herdsman-converters/lib/logger';
import {Zcl, Zdo} from 'zigbee-herdsman';
import {attributeKeyValue} from 'zigbee-herdsman/dist/controller/helpers/zclFrameConverter.js';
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
await set('live_position','OFF');
assert.deepEqual(sent.pop()[1][0xf108],{type:0x10,value:0});
await assert.rejects(set('live_position','off'));
await tz('motor_state').convertGet(entity,'motor_state',meta);
assert.deepEqual(sent.pop()[1],[0xf107]);
assert.equal(tz('motor_state').convertSet, undefined);
for (const [i,v] of ['stopped','opening','closing','unknown'].entries()) {
    assert.deepEqual(d.fromZigbee[0].convert(d,{data:{0xf107:i}}),{motor_state:v});
}
const out = {};
for(const c of model.fromZigbee.filter(c=>c.cluster==='closuresWindowCovering' && c.type.includes('readResponse'))) {
    Object.assign(out,c.convert(model,{endpoint:entity,device:meta.device,data:{currentPositionLiftPercentage:75,0xf105:255,0xf104:1,0xf100:250}},()=>{}, {}, meta));
}
assert.deepEqual(out,{position:25,estimated_position:25,state:'OPEN',uart_ready:true,poll_interval:250});
console.log('PASS: converter, position, state, settings, invalid and unknown values');

// Exercise herdsman's real ZCL serialization and unbind bookkeeping without a radio.
const devices = new Map();
function makeEndpoint(n) {
    const ieeeAddr = '0x' + String(n).padStart(16, '0');
    const ep = Endpoint.create(1,260,514,[0,1,0x102],[0x19],n,ieeeAddr);
    devices.set(ieeeAddr, {
        ieeeAddr, endpoints:[ep], getEndpoint:id=>id===1?ep:undefined, save(){},
        _customClusters:{}, get customClusters(){return this._customClusters;},
        addCustomCluster:Device.prototype.addCustomCluster,
    });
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
let firmware='1.0.02';
blind.sendRequest = async frame => {
    const bytes = frame.toBuffer();
    if (frame.cluster.ID===0 && bytes[2]===0) {
        assert.equal(bytes.readUInt16LE(3),0x4000);
        const data = Zcl.Frame.create(0,1,true,undefined,bytes[1],'readRsp',0,
            [{attrId:0x4000,status:0,dataType:0x42,attrData:firmware}],{}).toBuffer();
        return {clusterID:0,header:Zcl.Header.fromBuffer(data),data};
    }
    if (firmware==='1.0.02' && bytes[2]===0) assert(!frame.payload.some(a=>[0xf107,0xf108].includes(a.attrId)));
    if (bytes[2] === 6) records.push(bytes.subarray(3).toString('hex'));
};
blind.addBinding(0x0400, other);
blind.addBinding(0x0400, coordinator);
blind.addBinding(0x0406, coordinator);
other.addBinding(0x0102, blind);
await model.configure(blind.getDevice(),coordinator,model);
assert.equal(blind.configuredReportings.length,5);
records.length=0;
firmware='1.0.03';
for (let i=0; i<2; ++i) {
    await model.configure(blind.getDevice(), coordinator, model);
    assert.deepEqual(unbound, [0x0400,0x0406]);
    assert(blind.hasBind(0x0400, other) && other.hasBind(0x0102, blind));
    assert(blind.hasBind(0x0102, coordinator) && blind.hasBind(1, coordinator));
    assert(!blind.hasBind(0x0400, coordinator) && !blind.hasBind(0x0406, coordinator));
    assert.deepEqual(records.filter(hex => hex.slice(4,6)==='f1'), ['0004f11001004038','0005f11001004038','0006f13001004038','0007f13000000000']);
    records.length = 0;
    checkNames();
}
function checkNames() {
    assert.deepEqual(blind.configuredReportings.map(r=>r.attribute.name).sort(),
        ['batteryPercentageRemaining','currentPositionLiftPercentage','motorFault','motorState','reverseDirection','uartReady']);
}
// A restart must resolve the existing numeric reporting table without a new configure.
const dev = blind.getDevice();
dev._customClusters = {};
await model.onEvent({type:'start', data:{device:dev}});
checkNames();
assert.equal(records.length, 0);
assert.deepEqual(other.getDevice().customClusters, {});
const cover = dev.customClusters.closuresWindowCovering;
assert.equal(cover.commands.stop.ID, 2);
assert.equal(cover.attributes.currentPositionLiftPercentage.ID, 8);
for (const [type, cmd] of [['attributeReport','report'], ['readResponse','readRsp']]) {
    const payload = [[0xf104,16,1],[0xf105,16,0],[0xf106,48,1],[0xf107,48,2],[0xf108,16,1],[8,32,50]]
        .map(([attrId,dataType,attrData])=>({attrId,dataType,attrData,...(cmd==='readRsp'?{status:0}:{})}));
    const frame = Zcl.Frame.create(0,1,true,undefined,1,cmd,0x0102,payload,dev.customClusters);
    const bytes = frame.toBuffer();
    const parsed = Zcl.Frame.fromBuffer(0x0102,Zcl.Header.fromBuffer(bytes),bytes,dev.customClusters);
    const data = attributeKeyValue(parsed,undefined,dev.customClusters);
    assert.deepEqual(data,{uartReady:1,motorFault:0,reverseDirection:1,motorState:2,0xf108:1,currentPositionLiftPercentage:50});
    const result = {};
    for (const c of model.fromZigbee.filter(c=>c.cluster===cover.name && c.type.includes(type))) {
        Object.assign(result,c.convert(model,{type,endpoint:blind,device:dev,data},()=>{}, {}, meta));
    }
    assert.deepEqual(result,{uart_ready:true,motor_fault:false,reverse_direction:'back',motor_state:'closing',live_position:'ON',position:50,estimated_position:50,state:'OPEN'});
}
await model.onEvent({type:'stop',data:{ieeeAddr:dev.ieeeAddr}});
console.log('PASS: names after restart, ZCL report and read response, standard cover and battery preserved');
const warnings = [];
setLogger({debug(){}, info(){}, warning:msg=>warnings.push(msg), error:msg=>assert.fail(msg)});
rejectUnbind = true;
blind.addBinding(0x0406, coordinator);
await model.configure(blind.getDevice(), coordinator, model);
assert(blind.hasBind(0x0406, coordinator));
assert(warnings.some(msg => /legacy unbind 0x0406.*NOT_SUPPORTED/.test(msg)));
console.log('PASS: repeated Reconfigure, discrete reports, targeted unbind, NO_ENTRY, NOT_SUPPORTED and preserved binds');
