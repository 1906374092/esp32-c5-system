// Regenerate from the firmware root with node tools/assets/weather.mjs.
// The scene and symbols are vector artwork from the approved 480x320 mockup.
// rsvg-convert and ImageMagick are build-time tools only.
import {readFileSync, existsSync, writeFileSync} from 'node:fs';
import {fileURLToPath} from 'node:url';
import {resolve, dirname} from 'node:path';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import assert from 'node:assert/strict';

const here=dirname(fileURLToPath(import.meta.url));
const dir=resolve(here,'../../main/assets');
const font=process.env.QG_FONT||resolve(here,'../../../../work/ui-assets/NotoSansSC-Medium.otf');
assert.equal(createHash('sha256').update(readFileSync(font)).digest('hex'),'7633f5a016d4dd95e685a69633d818aabc4644c4b08e26bd35b1b30c45ed5dda');
const def=(id,svg)=>svg.replaceAll('@@',id);

function weatherIcon(id,kind){
 const sun=kind==='sun',rain=kind==='rain';
 return def(id,`<svg viewBox="0 0 48 42">
 <defs>
  <linearGradient id="@@sun" x1=".28" y1="0" x2=".65" y2="1"><stop stop-color="#fff182"/><stop offset="1" stop-color="#ffac20"/></linearGradient>
  <linearGradient id="@@cloud" x1=".28" y1="0" x2=".65" y2="1"><stop stop-color="#fff"/><stop offset="1" stop-color="#d7ecff"/></linearGradient>
 </defs>
 ${sun||kind==='cloud'?`<circle cx="${sun?24:32}" cy="${sun?21:13}" r="${sun?16:11}" fill="url(#@@sun)"/>`:''}
 ${sun?'':`<g transform="translate(0 ${rain?-7:-4})">
 ${rain||kind==='overcast'?'<path d="M17 23a8 8 0 0 1 3-14 10 10 0 0 1 18 3 7 7 0 0 1 1 14h-21Z" fill="#95b5d6"/>':''}
 <path d="M13 41a8 8 0 0 1-1-16 12 12 0 0 1 23-1 8.6 8.6 0 1 1 2 17Z" fill="url(#@@cloud)"/></g>`}
 ${rain?'<path d="m13 34-2 5m11-5-2 6m11-6-2 5" stroke="#74d5ff" stroke-width="3" stroke-linecap="round"/>':''}
 </svg>`);
}
function scene(id,kind,p){
 const night=kind==='night',wet=kind==='rain',dim=kind==='overcast'||wet;
 const colors=night?['#101b45','#36447e','#60568b']:wet?['#234167','#47648b','#778baa']:dim?['#345075','#5c7fa8','#92b1cf']:['#1b4692','#346fba','#79bdeb'];
 const w=p?320:480,h=p?244:176;
 const sx=p?224:399,sy=p?91:111,scale=p?.60:1;
 const stars=Array.from({length:29},(_,i)=>`<circle cx="${(73*i+19)%w}" cy="${(43*i+17)%113}" r="${.3+i%5*.19}" fill="#e4fbff" opacity=".68"/>`).join('');
 const rain=Array.from({length:36},(_,i)=>`<path d="M${(i*113)%w} ${(i*53)%h}l-4 11" stroke="#dbedff" opacity=".32" stroke-width="1.6" stroke-linecap="round"/>`).join('');
 const glow=`<g transform="translate(${sx} ${sy}) scale(${scale})">
  <circle r="82" fill="#fff7df" opacity=".11"/><circle r="60" fill="#fff7df" opacity=".21"/>
  ${night?'<path d="M-11-41a43 43 0 1 0 52 55 42 42 0 0 1-52-55Z" fill="#fff7cd"/>':'<circle r="42" fill="#ffe59a"/>'}
 </g>`;
 const cloud=`<g transform="translate(399 111)" opacity="${dim?.68:1}">
  <path d="M-100 63q0-25 22-26c2-14 13-24 32-19 17-34 66-24 67 15 24-4 38 8 44 20q9-7 35-4v71h-200z" fill="#eaf8ff"/>
  <path d="M-90 67q18-28 44-17 16-28 42-12 30-37 104-40v122h-190z" fill="#c5e9fa"/>
  <path d="M-55 84q26-29 58-16 34-45 97-38v90H-55z" fill="#8ac2e9"/>
 </g>`;
 const figure=night?stars+glow:p
   ?weatherIcon(id,kind).replace('<svg ','<svg x="184" y="56" width="80" height="70" ')
   :(dim?'':glow)+(kind==='sun'?'':cloud);
 return def(id,`<svg viewBox="0 0 ${w} ${h}">
  <defs>
    <linearGradient id="@@air" x1="0" y1=".16" x2="1" y2=".70"><stop stop-color="${colors[0]}"/><stop offset=".54" stop-color="${colors[1]}"/><stop offset="1" stop-color="${colors[2]}"/></linearGradient>
    <linearGradient id="@@veil" x1="0" x2="0" y1="0" y2="1"><stop stop-color="#153163" stop-opacity=".19"/><stop offset=".38" stop-color="#153163" stop-opacity="0"/><stop offset="${p?.72:.77}" stop-color="#214a80" stop-opacity="${p?.46:.06}"/><stop offset="1" stop-color="#214a80"/></linearGradient>
  </defs>
  <rect width="100%" height="100%" fill="url(#@@air)"/>
  ${figure}
  ${p?'<path d="M227 227Q230 204 260 205Q270 183 295 191Q302 164 320 164V244H227Z" fill="#eaf8ff" opacity=".52"/>':''}
  <path d="M0 ${h-34}q20-14 43 3c30-4 49 6 57 31H0Z" fill="#eaf8ff" opacity=".32"/>
  ${wet?rain:''}
  <rect width="100%" height="100%" fill="url(#@@veil)"/>
 </svg>`);
}

const extraIcons={
 snow:'<path d="M13 24a8 8 0 0 1-2-15 12 12 0 0 1 22 1 7 7 0 0 1 2 14Z" fill="#ecf8ff"/><path d="M13 29v8m-3-6 6 4m-6 0 6-4m10 0v9m-4-7 8 5m-8 0 8-5m8-5v8m-3-6 6 4m-6 0 6-4" stroke="#a8e1ff" stroke-linecap="round" stroke-width="2"/>',
 storm:'<path d="M13 26a8 8 0 0 1-2-15 12 12 0 0 1 22 1 7 7 0 0 1 2 14Z" fill="#cbdef0"/><path d="M22 19h9l-5 9h6L18 41l3-10h-6Z" fill="#ffcb5a"/>',
 fog:'<path stroke="#c3daef" stroke-linecap="round" stroke-width="4" d="M6 11h26m-19 7h28M5 25h31m-20 7h25"/>',
 night:'<path d="M26 4a17 17 0 1 0 14 23A17 17 0 0 1 26 4Z" fill="#fff5c5"/><path d="m35 6 2 5 5 2-5 2-2 5-2-5-5-2 5-2Z" fill="#fff"/>',
 unknown:'<circle cx="24" cy="21" r="16" fill="none" stroke="#bed7ef" stroke-width="3"/><path d="M18 16a6 6 0 1 1 10 4q-4 3-4 5m0 5v.2" stroke-width="4" fill="none" stroke="#bed7ef" stroke-linecap="round"/>'
};
const buttons=[
 '<path d="m15 5-7 7 7 7"/>',
 '<path d="m6 9 6 6 6-6"/>',
 '<path d="M20 10a8 8 0 1 0-.8 6M20 4v6h-6"/>',
 '<path d="M12 3v17m-6-6 6 6 6-6"/>',
 '<path d="M12 21V4m-6 6 6 6"/>'
];
function run(program,args,input) {
 return execFileSync(program,args,{input,maxBuffer:8*1024*1024});
}
function raster(svg,w,h,mode='bgra',cropH=h){
 const source=svg.replace('<svg ','<svg xmlns="http://www.w3.org/2000/svg" ');
 const png=run('rsvg-convert',['-w',String(w*3),'-h',String(h*3)],source);
 const pix=run('magick',['png:-','-filter','Lanczos','-resize',w+'x'+h+'!','-crop',w+'x'+cropH+'+0+0','+repage','-depth','8',mode+':-'],png);
 assert.equal(pix.length,w*cropH*(mode==='bgra'?4:3));
 return pix;
}
function to565(rgb) {
 const out=Buffer.alloc(rgb.length*2/3);
 for(let k=0,i=0;k<rgb.length;k+=3,i+=2){
   const r=Math.round(rgb[k]*31/255),g=Math.round(rgb[k+1]*63/255),b=Math.round(rgb[k+2]*31/255);
   out.writeUInt16LE((r<<11)|(g<<5)|b,i);
 }
 return out;
}
// Packet header: high bit repeats one 16-bit pixel, low 7 bits store count-1.
function pack(buf) {
 const words=new Uint16Array(buf.buffer,buf.byteOffset,buf.length/2);
 const out=[];
 let i=0;
 while(i<words.length){
   let n=1;
   while(n<128&&words[i+n]===words[i])n++;
   if(n>=2)out.push(128+n-1,buf[2*i],buf[2*i+1]);
   else{
     while(n<128&&i+n<words.length&&words[i+n]!==words[i+n+1])n++;
     out.push(n-1,...buf.subarray(2*i,2*(i+n)));
   }
   i+=n;
 }
 const check=Buffer.alloc(buf.length);
 let written=0;
 for(let p=0;p<out.length;){
   const tag=out[p++];
   for(let n=(tag&127)+1;n;n--){
     check[written++]=out[p];check[written++]=out[p+1];
     if(!(tag&128))p+=2;
   }
   if(tag&128)p+=2;
 }
 assert.equal(written,check.length);
 assert.deepEqual(check,buf);
 return Buffer.from(out);
}
const chunks=[],scenes=[],images=[];
let offset=0;
function add(array,buf,w,h) {
 const pad=(4-offset%4)%4;
 chunks.push(Buffer.alloc(pad),buf);
 offset+=pad;
 array.push({offset,size:buf.length,w,h});
 offset+=buf.length;
}
const skies=['cloud','sun','overcast','rain','night'];
for(const p of [false,true]){
 const w=p?320:480,h=p?244:176;
 for(const kind of skies){
   const rgb=raster(scene('sky',kind,p),w,h,'rgb');
   add(scenes,pack(to565(rgb)),w,h);
 }
}
function svg(v,art){return '<svg viewBox="0 0 '+v+'">'+art+'</svg>'}
const icons=['cloud','sun','overcast','rain','night','snow','storm','fog','unknown'];
for(const kind of icons){
 const art=extraIcons[kind]?svg('48 42',extraIcons[kind]):weatherIcon('icon',kind);
 add(images,raster(art,32,28),32,28);
}
for(const [i,d] of buttons.entries()){
 const w=[24,16,22,16,16][i];
 const art=svg('24 24','<g fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">'+d+'</g>');
 add(images,raster(art,w,w),w,w);
}
// A8 digits keep temperature legible at arm's length without another full font.
for(const digit of '0123456789-°'){
 const degree=digit==='°',w=degree?23:40,h=60;
 const pix=run('magick',['-size',w+'x'+h,'xc:none','-font',font,'-pointsize',degree?'44':'68','-fill','white',
   '-draw','text '+(degree?'0':'1')+','+(degree?'38':'55')+' "'+digit+'"',
   '-alpha','extract','-depth','8','gray:-']);
 assert.equal(pix.length,w*h);
 assert(pix.some(v=>v>240));
 if(digit>='0'&&digit<='9'){
   assert(pix.subarray(0,w*15).some(v=>v>240));
   assert(pix.subarray(w*45).some(v=>v>240));
 }
 add(images,pix,w,h);
}
function emit(name,data){
 const path=resolve(dir,name);
 if(!existsSync(path)||!readFileSync(path).equals(Buffer.from(data)))writeFileSync(path,data);
}
const packed=Buffer.concat(chunks);
assert.equal(offset,packed.length);
const metadata=['// Generated by tools/assets/weather.mjs. The package contains only pixel data.',
 '#pragma once',
 'static const struct {uint32_t offset, size;uint16_t w,h;} wx_scene_map[]={'];
for(const a of scenes) metadata.push('    {'+[a.offset,a.size,a.w,a.h].join(',')+'},');
metadata.push('};','static const lv_image_dsc_t wx_sprites[]={');
for(const [i,a] of images.entries()){
 const alpha=i>=icons.length+buttons.length;
 metadata.push('    {.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_'+(alpha?'A8':'ARGB8888')+',.w='+a.w+',.h='+a.h+',.stride='+(alpha?a.w:a.w*4)+'},.data_size='+a.size+',.data=weather_start+'+a.offset+'},');
}
metadata.push('};','');
emit('weather.bin',packed);
emit('weather_assets.h',metadata.join('\n'));
console.log('Weather scenes',scenes.map(a=>a.size),'bytes total',packed.length);
