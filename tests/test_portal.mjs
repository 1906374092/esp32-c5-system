// Exercise the exact device-side JavaScript with a local DOM and HTTP fixture.
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';
import assert from 'node:assert/strict';
const source=readFileSync(new URL('../main/phone_page.h',import.meta.url),'utf8');
const article=source.split('static const char phone_page[]=')[1].trim().slice(0,-1);
const html=article.trim().split('\n').map(v=>JSON.parse(v.trim())).join('');
assert.ok(html.indexOf('id="network"')<html.indexOf('id="settings"'));
const script=html.match(/<script>([\s\S]+)<\/script>/)[1];
let focused;
class El {
    constructor(){this.children=[];this.value='';this.checked=false;}
    focus(){focused=this;} reset(){} append(...children){this.children.push(...children);}
    replaceChildren(){this.children=[];} add(child){this.append(child);}
    setAttribute(name,value){this[name]=value;}
}
const fields=Object.fromEntries([...html.matchAll(/ id="(\w+)"/g)].map(([,id])=>[id,new El()]));
const main=new El();
const document={
    getElementById:id=>{assert.ok(fields[id],id);return fields[id];},
    querySelector:t=>{assert.equal(t,'main');return main;},querySelectorAll:()=>[],
    createElement:()=>new El()
};
const queue=[],timers=new Map();
const status={phase:'ready',error:'',scanning:true,networks:[]};
const results={ssid:'',zone:480,city:'',events:[],...status};
let unavailable=false,rejection='';
const fetch=async(url,options)=>{
    if(url==='/status'){
        assert.equal(options.cache,'no-store');
        assert.equal(options.body,undefined);
        if(unavailable)throw Error('lost hotspot');
        return {ok:true,json:async()=>status};
    }
    assert.equal(url,'/api');
    if(options.body){
        assert.equal(options.headers['X-QG'],'1');
        const cmd=JSON.parse(options.body);
        queue.push(cmd);
        if(unavailable)throw Error('lost response');
        if(rejection)return {ok:false,text:async()=>rejection};
        if(cmd.action==='event') results.events=[{...cmd,id:17}];
        if(cmd.action==='delete') results.events=[];
    }
    return {ok:true,json:async()=>results};
};
runInNewContext(script,{document,fetch,Option:El,AbortController,confirm:()=>true,
    setTimeout(fn,ms){timers.set(fn,ms);return fn;},clearTimeout(fn){timers.delete(fn);}});
const loop=()=>new Promise(resolve=>setImmediate(resolve));
async function poll(){
    const list=[...timers].filter(([,ms])=>ms<4000);
    assert.equal(list.length,1,'exactly one status poll pending');
    const [[fn]]=list;
    timers.delete(fn);fn();await loop();
}
const send=async(el)=>{fields[el].onsubmit({preventDefault(){}});await loop();return queue.at(-1);};
await loop();
assert.equal(main.hidden,false);
assert.ok(fields.scan.disabled&&fields.connect.disabled);
assert.ok(fields.network.hidden&&!fields.chooser.hidden);
status.scanning=false;
status.networks=[
    {ssid:'<b>客厅 & 5G</b>',rssi:-56,security:'personal',channel:36},
    {ssid:'Guest',rssi:-82,security:'open',channel:11},
    {ssid:'Office',rssi:-70,security:'enterprise',channel:100},
    {ssid:'Legacy',rssi:-42,security:'unsupported',channel:1},
];
await poll();
assert.equal(queue.length,0,'automatic scan needs no phone POST');
assert.equal(fields.networks.children[0].children[0].textContent,status.networks[0].ssid);
assert.equal(fields.networks.children[0].children[1].className,'s3');
assert.equal(fields.networks.children[1].children[1].className,'s1');
assert.match(fields.networks.children[0].children[2].textContent,/5 GHz.*需要密码/);
assert.match(fields.networks.children[1].children[2].textContent,/2.4 GHz.*免密/);
assert.equal(fields.networks.children[0].children[3].textContent,'-56 dBm');
const select=i=>fields.networks.children[i].onclick();
select(0);
assert.ok(!fields.network.hidden&&fields.chooser.hidden&&fields.nameField.hidden);
assert.ok(fields.password.required&&!fields.credentials.hidden);
assert.equal(focused,fields.password);
assert.equal(fields.ssid.value,status.networks[0].ssid);
assert.equal(fields.target.textContent,status.networks[0].ssid);
assert.equal(fields.networks.children[0]['aria-pressed'],'true');
fields.password.value='secret-from-home';
await send('network');
status.phase='failed';status.error='密码错误';await poll();
assert.equal(fields.password.value,'secret-from-home');
fields.change.onclick();select(0);
assert.equal(fields.password.value,'secret-from-home','same SSID keeps its password');
fields.change.onclick();select(1);
assert.ok(fields.credentials.hidden&&!fields.password.required);
assert.equal(fields.password.value,'','do not reuse the password for a different SSID');
assert.equal(focused,fields.connect);
fields.password.value='simulated-autofill';
assert.deepEqual(await send('network'),{action:'wifi',ssid:'Guest',key:''});
status.phase='failed';status.error='无法加入网络';await poll();
const submitted=queue.length;
for(const [i,reason] of [[2,/企业认证/],[3,/加密方式/]]){
    fields.change.onclick();select(i);
    assert.ok(fields.credentials.hidden&&fields.connect.hidden);
    assert.match(fields.result.textContent,reason);
    await send('network');
}
assert.equal(queue.length,submitted,'unsupported networks cannot submit credentials');
fields.change.onclick();fields.manual.onclick();
assert.equal(focused,fields.ssid);
assert.ok(!fields.nameField.hidden&&!fields.credentials.hidden&&!fields.password.required);
fields.ssid.value='other';fields.ssid.oninput();
fields.password.value='other-fixture-pass';
fields.ssid.value=' 隐藏网络 ';fields.ssid.oninput();
assert.equal(fields.password.value,'');
assert.equal(fields.networks.children[0]['aria-pressed'],'false');
fields.change.onclick();
await fields.scan.onclick();
assert.equal(queue.at(-1).action,'scan');
status.phase='ready';status.error='';
status.scanning=true;await poll();
status.scanning=false;status.networks=[];await poll();
assert.match(fields.near.textContent,/手动输入/);
fields.manual.onclick();
assert.equal(fields.ssid.value,' 隐藏网络 ');
assert.equal(fields.zone.children.length,105);
fields.city.value='  杭州  ';
assert.equal((await send('settings')).city,'杭州');
fields.title.value='读书';fields.date.value='2026-12-19';fields.when.value='20:00';
assert.equal((await send('entry')).id,0);
assert.equal(fields.list.children.length,1);
fields.list.children[0].children[1].onclick();
fields.done.checked=true;
assert.equal((await send('entry')).id,17);
assert.equal(queue.at(-1).done,true);
fields.list.children[0].children[2].onclick();
await loop();assert.equal(queue.at(-1).action,'delete');assert.equal(fields.list.children.length,0);
fields.password.value='fixture-pass';fields.reveal.onclick();
assert.equal(fields.password.type,'text');
rejection='网络名称限 32 字节';
assert.deepEqual(await send('network'),{action:'wifi',ssid:' 隐藏网络 ',key:'fixture-pass'});
assert.equal(fields.result.textContent,rejection);
assert.equal(fields.password.type,'password');
assert.equal(fields.password.value,'fixture-pass');
rejection='';
await send('network');
const before=queue.length;
await send('network');assert.equal(queue.length,before,'do not submit twice');
assert.ok(fields.wifi.disabled&&!main.hidden);
status.phase='connecting';await poll();
assert.match(fields.result.textContent,/信道/);
status.phase='failed';status.error='密码错误，请重新输入';await poll();
assert.equal(fields.result.textContent,status.error);
assert.equal(fields.password.value,'fixture-pass');
assert.ok(!fields.wifi.disabled&&!main.hidden);
fields.password.value='new-fixture-pass';
await send('network');
status.phase='unsaved';status.error='已连接，保存失败';await poll();
assert.match(fields.result.textContent,/保存失败/);
assert.equal(fields.password.value,'new-fixture-pass');
assert.ok(!fields.wifi.disabled);
unavailable=true;
await send('network');
const last=queue.length;
for(let i=0;i<4;i++)await poll();
assert.ok(!fields.retry.hidden);
assert.match(fields.result.textContent,/设备屏幕/);
unavailable=false;status.phase='connected';status.error='';
fields.retry.onclick();await loop();
assert.equal(queue.length,last,'a lost response must not cause password retransmission');
assert.equal(fields.password.value,'');assert.ok(!main.hidden);
assert.match(fields.result.textContent,/已连接并保存/);
assert.ok(!fields.close.disabled);
await fields.close.onclick();
assert.equal(queue.at(-1).action,'close');assert.ok(main.hidden);
console.log('PASS: phone scan, bands and security, password focus/isolation, hidden SSID, retry, hotspot loss, save, time and events');
