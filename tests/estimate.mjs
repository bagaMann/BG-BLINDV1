import assert from 'node:assert/strict';
import {prepareDefinition} from 'zigbee-herdsman-converters';
import definition from '../zigbee2mqtt/BG-BLINDV1.mjs';

const model = prepareDefinition(definition);
const converters = model.fromZigbee.filter(c => c.cluster === 'closuresWindowCovering');
assert(model.options.some(o=>o.name==='opening_seconds'));
assert(model.options.some(o=>o.name==='closing_seconds'));
const ticks = new Map();
let time=0, seq=0;
const schedule=(fn,ms,repeat)=>{ticks.set(++seq,{fn,due:time+ms,repeat});return seq;};
globalThis.performance={now:()=>time};
globalThis.setInterval=(fn,ms)=>schedule(fn,ms,ms);
globalThis.setTimeout=(fn,ms)=>schedule(fn,ms,0);
globalThis.clearTimeout=globalThis.clearInterval=id=>ticks.delete(id);
function wait(ms) {
    const until=time+ms;
    for(;;){
        const next=[...ticks].sort((a,b)=>a[1].due-b[1].due)[0];
        if (!next || next[1].due>until) break;
        const [id,t]=next;
        time=t.due;
        if(t.repeat) t.due+=t.repeat;
        else ticks.delete(id);
        t.fn();
    }
    time=until;
}
function makeBlind(id,position,options={}) {
    const device={ieeeAddr:id,meta:{},saves:0,save(){this.saves++;}};
    const state={position};
    const endpoint={ID:1};
    const published=[];
    const publish=result=>{
        assert.deepEqual(Object.keys(result),['estimated_position']);
        published.push(result.estimated_position);
        Object.assign(state,result);
    };
    function receive(data,type='attributeReport'){
        const msg={device,endpoint,type,data};
        const result={};
        for(const c of converters) Object.assign(result,c.convert(model,msg,publish,options,{device,state,mapped:model}));
        Object.assign(state,result);
        return result;
    }
    return {device,state,published,receive};
}
const a=makeBlind('a',0);
a.receive({motorState:1});
wait(20000);
assert.equal(a.published.length,0);
a.receive({motorState:0});
wait(1000);
a.receive({currentPositionLiftPercentage:0});
assert.deepEqual(a.device.meta.bgBlindSeconds,{opening:20});
assert.equal(a.state.estimated_position,100);
a.receive({motorState:2});
wait(16000);
a.receive({currentPositionLiftPercentage:100,motorState:0});
assert.deepEqual(a.device.meta.bgBlindSeconds,{opening:20,closing:16});
assert.equal(a.device.saves,2);
assert.equal(ticks.size,0);
a.receive({motorState:1});
wait(5000);
assert.deepEqual(a.published,[5,10,15,20,25]);
assert.equal(a.state.position,0);
assert.equal(a.state.state,'CLOSE');
a.receive({motorState:1}); // repeat must not reset elapsed time
wait(1000);
assert.equal(a.state.estimated_position,30);
a.receive({motorState:0});
wait(1200);
a.receive({currentPositionLiftPercentage:68});
assert.equal(a.state.estimated_position,32);
assert.equal(a.state.position,32);
assert.equal(a.device.saves,2);
assert.equal(ticks.size,0);
// No RF start: only synchronize the final position.
a.receive({currentPositionLiftPercentage:0});
assert.equal(a.state.estimated_position,100);
assert.equal(ticks.size,0);
a.receive({motorState:2},'readResponse');
assert.equal(ticks.size,0);
a.receive({motorState:2});
const b=makeBlind('b',10,{opening_seconds:10,closing_seconds:20});
b.receive({motorState:1});
wait(4000);
assert.equal(a.state.estimated_position,75);
assert.equal(b.state.estimated_position,50);
b.receive({motorState:2});
wait(2000);
assert.equal(b.state.estimated_position,40);
b.receive({motorFault:1});
assert.equal(b.state.estimated_position,null);
wait(10000);
assert.equal(a.state.estimated_position,1);
a.receive({currentPositionLiftPercentage:100});
wait(1000);
a.receive({motorState:0});
assert.equal(a.state.estimated_position,0);
assert.equal(a.device.saves,2);
assert.equal(ticks.size,0);
const c=makeBlind('c',100,{opening_seconds:20,invert_cover:true});
c.receive({motorState:1});
wait(4000);
assert.equal(c.state.estimated_position,80);
await model.onEvent({type:'stop',data:{ieeeAddr:'c'}});
assert.equal(ticks.size,0);
const d=makeBlind('d',0,{opening_seconds:10});
d.receive({motorState:1});
wait(91000);
assert.equal(d.state.estimated_position,null);
assert.equal(ticks.size,0);
console.log('PASS: independent calibration, separate estimate, actual position, STOP, reversal, RF final only, fault, inversion, timeout and cleanup');
