// Exercise the embedded page's real script with deterministic in-memory responses.
import {readFileSync} from 'node:fs';
import assert from 'node:assert/strict';
import {runInNewContext} from 'node:vm';

const html=readFileSync(new URL('../web/manager.html',import.meta.url),'utf8');
const script=html.match(/<script>([\s\S]+?)<\/script>/)[1];
const ids=[...html.matchAll(/ id="([^"]+)"/g)].map(m=>m[1]);
assert.equal(ids.length,new Set(ids).size,'duplicate DOM ids');
assert.doesNotMatch(script,/localStorage|sessionStorage|innerHTML|document\.cookie/);
const downloads=[];
class Element {
  constructor(tag){this.tag=tag;this.textContent='';this.children=[];this.dataset={};this.classList={toggle(){},add(){},remove(){}}}
  setAttribute(k,v){this[k]=v} removeAttribute(k){delete this[k]}
  append(...els){this.children.push(...els)} replaceChildren(...els){this.children=els}
  get childElementCount(){return this.children.length}
  focus(){} remove(){} showModal(){this.open=true} close(){this.open=false}
  click(){if(this.tag==='a')downloads.push(this.download);return this.onclick?.()}
}
const settle=()=>new Promise(r=>setImmediate(r));
function harness(hash=''){
  const fields=Object.fromEntries(ids.map(id=>[id,new Element('field')]));
  for(const [,id] of html.matchAll(/<[^>]* id="([^"]+)"[^>]* hidden[ >]/g))fields[id].hidden=true;
  const tabs=Array.from(html.matchAll(/data-(page)="(\w+)"/g),m=>Object.assign(new Element('button'),{dataset:{[m[1]]:m[2]}}));
  const doc={body:new Element('body'),getElementById(id){assert.ok(fields[id],id);return fields[id]},
    createElement:t=>new Element(t),createElementNS:(_,t)=>new Element(t),
    querySelectorAll:key=>key==='[data-page]'?tabs:[]};
  const calls=[],code=hash==='#ap'?'ap':'012345';
  const state={left:600,version:'0.10.0',mode:code==='ap'?'ap':'lan',sd:true,total:1e9,free:8e8,
    battery:93,charging:true,apps:[{id:6,kind:'builtin',installed:true,name:'设置',description:''}]};
  const file={name:'中文 #&+ 文件.txt',dir:false,size:4};
  const folder=name=>({name,dir:true,size:0});
  let expired=false,truncate=false,next=1;
  class MockXHR {
    constructor(){this.headers={};this.upload={}}
    open(method,path){this.method=method;this.path=path}
    setRequestHeader(k,v){this.headers[k]=v}
    send(body){
      const path=this.path,header=this.headers['X-QG-Path'];
      const full=header&&decodeURIComponent(header);
      calls.push({body,path,header,full,method:this.method});
      assert.equal(this.headers['X-QG'],'1');
      assert.ok(!path.includes('session-secret'));
      const answer=(v,status=200)=>{
        this.status=status;this.responseText=JSON.stringify(v);
        if(this.responseType==='blob')this.response=new Blob([this.responseText]);
        this.onload();
      };
      if(path==='/m/pair'){
        assert.equal(this.headers['X-QG-Token'],undefined);
        return body===code?answer({token:'session-secret'}):answer({error:'配对码不正确'},401);
      }
      assert.equal(this.headers['X-QG-Token'],'session-secret');
      if(expired)return answer({error:'请重新配对'},401);
      const app=state.apps[1];
      if(path==='/m/state')return answer(state);
      if(path==='/m/upload'){
        this.upload.onprogress({loaded:123,total:123,lengthComputable:true});
        if(app && app.version===body.version)return answer({ok:true,id:12,version:app.version,update:false});
        if(!app)state.apps.push({id:12,name:'设备信息',kind:'native',description:'<svg onload=x>',installed:false,version:next,canInstall:true});
        else app.update=next;
        return answer({ok:true,id:12,version:next++,update:!!app});
      }
      if(path==='/m/action'){
        const op=JSON.parse(body);
        assert.equal(op.id,12);assert.equal(op.version,op.action==='update'?app.update:app.version);
        if(op.action==='update'){app.version=op.version;app.update=0}
        app.installed=op.action!=='uninstall';app.canInstall=!app.installed;app.canRemove=app.installed;
        return answer({ok:true});
      }
      if(path.startsWith('/m/files?')){
        assert.equal(this.method,'GET');assert.ok(full.startsWith('/'));
        assert.equal(header,encodeURIComponent(full));
        assert.match(path,/^\/m\/files\?offset=\d+$/);
        if(full==='/不可读')return answer({error:'目录读取失败'},409);
        if(full==='/'&&path.endsWith('offset=0'))return answer({files:[file,folder('相片')],more:true,next:2});
        if(full==='/')return answer({files:[folder('不可读'),{...file,name:'.env'}],more:false,next:4});
        return answer({files:full==='/相片'?[folder('中文 &+%'),file]:[],more:false,next:2});
      }
      if(path==='/m/get'){
        assert.equal(this.method,'GET');assert.equal(full,'/'+file.name);
        this.status=200;this.response=new Blob([truncate?'abc':'abcd']);return this.onload();
      }
      if(path==='/m/put'||path==='/m/mkdir'){
        assert.equal(this.method,'POST');assert.equal(header,encodeURIComponent(full));
        if(path==='/m/mkdir')assert.equal(body,'');
        if(full.endsWith('/dup.txt'))return answer({error:'已有同名文件'},409);
        return answer({ok:true});
      }
      assert.ok(['/m/logout','/m/setup'].includes(path),path);assert.equal(body,'1');answer({ok:true});
    }
  }
  let cleaned=false,timer;
  runInNewContext(script,{location:{hash,pathname:'/',search:''},history:{replaceState(_a,_b,p){assert.equal(p,'/');cleaned=true}},
    setInterval:f=>timer=f,setTimeout:f=>f(),document:doc,XMLHttpRequest:MockXHR,TextEncoder,URL,Blob});
  const btn=name=>tabs.find(t=>t.dataset.page===name);
  const drop=async (file,app=false)=>{
    fields[app?'dropApp':'dropFile'].ondrop({preventDefault(){},dataTransfer:{files:[file]}});await settle();
  };
  return {fields,calls,btn,state,drop,file,cleaned,timer,expire:()=>expired=true,truncate:()=>truncate=true};
}
const h=harness('#012345'),e=h.fields;
await settle();assert.ok(h.cleaned);assert.equal(e.desk.hidden,false);
assert.equal(h.calls[0].body,'012345');assert.equal(e.setup.hidden,false);
assert.equal(e.readonly.children[0].children.length,3);
await h.drop({name:'bad.exe',size:300},true);assert.match(e.message.textContent,/qapp/);
assert.equal(h.calls.length,2);
await h.drop({name:'12.qapp',size:4455},true);
const act=()=>e.natives.children[0].children[2].children;
assert.equal(e.natives.children[0].children[1].children[1].textContent,'<svg onload=x>');
assert.ok(!h.state.apps[1].installed);
assert.equal(act()[0].textContent,'安装');act()[0].click();assert.ok(e.confirm.open);
e.cancel.click();assert.ok(!h.state.apps[1].installed);
act()[0].click();e.yes.click();await settle();assert.ok(h.state.apps[1].installed);
await h.drop({name:'12.qapp',size:4600},true);assert.equal(act()[1].textContent,'更新');
act()[1].click();e.yes.click();await settle();assert.equal(h.state.apps[1].version,2);
await h.drop({name:'12.qapp',size:4600,version:2},true);
assert.match(e.message.textContent,/已安装 v2，无需重复安装/);
assert.equal(act().length,1);assert.equal(act()[0].textContent,'卸载');
act()[0].click();e.yes.click();await settle();assert.ok(!h.state.apps[1].installed);
await h.btn('transfer').click();
const last=path=>h.calls.findLast(c=>c.path===path);
assert.equal(last('/m/files?offset=0').header,'%2F');
assert.equal(e.target.textContent,'/');assert.ok(!e.pickFile.disabled);
assert.ok(!e.more.hidden);await e.more.click();assert.equal(e.fileList.childElementCount,2);
assert.equal(e.folders.childElementCount,2);assert.equal(last('/m/files?offset=2').full,'/');
assert.equal(e.folders.children[0].children[1].children[0].textContent,'相片');
await e.fileList.children[0].children[2].click();assert.deepEqual(downloads,[h.file.name]);
assert.equal(last('/m/get').header,encodeURIComponent('/'+h.file.name));
h.truncate();await e.fileList.children[0].children[2].click();assert.equal(downloads.length,1);assert.match(e.message.textContent,/文件大小/);
await h.drop(h.file);assert.equal(last('/m/put').full,'/'+h.file.name);
assert.equal(last('/m/put').body,h.file);
await h.drop({name:'dup.txt',size:2});assert.match(e.message.textContent,/同名/);
for(const name of ['../secret','.', '..','end.','end ','a:b','x\\y','file?','a\0b','含'.repeat(86)]){
  const n=h.calls.length;await h.drop({name,size:2});assert.equal(h.calls.length,n,name);
}
const n=h.calls.length;await h.drop({name:'big',size:32*1048576+1});assert.equal(h.calls.length,n);
await h.drop({name:'汉'.repeat(85),size:32*1048576});assert.equal(last('/m/put').full,'/'+'汉'.repeat(85));
await e.folders.children[0].click();assert.equal(e.target.textContent,'/相片');
await h.drop({name:'.env',size:3});assert.equal(last('/m/put').full,'/相片/.env');
await h.drop({name:'自由格式.bin',size:9});assert.equal(last('/m/put').header,encodeURIComponent('/相片/自由格式.bin'));
await e.folders.children[0].click();assert.equal(e.target.textContent,'/相片/中文 &+%');
const makeDir=async name=>{e.newDir.click();e.folderName.value=name;await e.mkdirForm.onsubmit({preventDefault(){}})};
await makeDir('..');assert.equal(last('/m/mkdir'),undefined);
await makeDir('dup.txt');assert.match(e.message.textContent,/同名/);assert.equal(e.target.textContent,'/相片/中文 &+%');
await makeDir('.草稿');assert.equal(last('/m/mkdir').full,'/相片/中文 &+%/.草稿');
assert.equal(last('/m/mkdir').body,'');assert.equal(e.target.textContent,'/相片/中文 &+%/.草稿');
assert.ok(e.mkdirForm.hidden);assert.equal(e.crumbs.children.length,7);
await e.crumbs.children[2].click();assert.equal(e.target.textContent,'/相片');
e.pickFile.click();await e.crumbs.children[0].click();assert.equal(e.target.textContent,'/');
let before=h.calls.length;
e.file.files=[h.file];e.file.onchange();await settle();assert.equal(h.calls.length,before,'stale selection must not upload');
await e.more.click();await e.folders.children[1].click();
assert.match(e.message.textContent,/读取失败/);assert.ok(e.newDir.disabled&&e.pickFile.disabled);
assert.ok(e.more.hidden);before=h.calls.length;await h.drop(h.file);assert.equal(h.calls.length,before);
await e.crumbs.children[0].click();assert.equal(e.target.textContent,'/');assert.ok(!e.pickFile.disabled);
e.pickFile.click();e.file.files=[h.file];e.file.onchange();await settle();assert.equal(last('/m/put').full,'/'+h.file.name);
await h.btn('network').click();e.setup.click();e.cancel.click();assert.ok(!h.calls.some(c=>c.path==='/m/setup'));
e.setup.click();e.yes.click();await settle();assert.ok(e.desk.hidden&&!e.setupLink.hidden);
const ap=harness('#ap');await settle();assert.equal(ap.calls[0].body,'ap');assert.equal(ap.fields.hotspot.hidden,false);
await ap.fields.logout.click();assert.ok(ap.fields.desk.hidden);
const manual=harness();manual.fields.pin.value='654321';manual.fields.join.onsubmit({preventDefault(){}});await settle();
assert.match(manual.fields.pairMsg.textContent,/不正确/);
manual.fields.pin.value='012345';manual.fields.join.onsubmit({preventDefault(){}});await settle();assert.equal(manual.fields.desk.hidden,false);
manual.expire();await manual.fields.refresh.click();assert.ok(manual.fields.desk.hidden);assert.match(manual.fields.pairMsg.textContent,/重新配对/);
console.log('PASS: PIN/QR/AP, expiring sessions, package lifecycle, root + nested folders, mkdir, paging, path headers, stale picker, transfer integrity, Wi-Fi handoff and logout');
