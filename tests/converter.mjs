import assert from 'node:assert/strict';
import {prepareDefinition} from 'zigbee-herdsman-converters';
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
