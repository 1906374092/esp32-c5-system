// Build the approved orb artwork and compact state variants.
// node tools/assets/voice-orb.mjs   (rsvg-convert + ImageMagick; build time only)
import { execFileSync } from 'node:child_process';
import { writeFileSync } from 'node:fs';
import assert from 'node:assert/strict';
const symbols={
 back:'<path d="m14.8 5-7 7 7 7"/>',
 history:'<rect x="3" y="4" width="18" height="16" rx="5"/><path d="M7 9h10M7 14h6"/>',
 mic:'<rect x="8.5" y="2" width="7" height="13" rx="3.5"/><path d="M5 10v1a7 7 0 0 0 14 0v-1m-7 8v4"/>',
 pause:'<path stroke-width="3.7" d="M8 5v14M16 5v14"/>',
 play:'<path fill="currentColor" stroke="none" d="M6 4.5c0-1.6 1.2-2 2.6-1.2l11.1 7.3q1.8 1.4 0 2.8L8.6 20.7C7.2 21.5 6 21 6 19.5Z"/>',
 end:'<rect x="4.5" y="4.5" width="15" height="15" rx="4" fill="currentColor" stroke="none"/>',
 wifi:'<path d="M2 8Q12-.8 22 8M5 12q7-6 14 0m-11 4q4-3.5 8 0"/><circle cx="12" cy="19" r="1.5" fill="currentColor" stroke="none"/>',
};
const icon=k=>'<svg class="ic" viewBox="0 0 24 24" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round" fill="none" aria-hidden="true">'+symbols[k]+'</svg>';
// The base is opaque RGB565. Each state changes only the area behind the bars.
function spirit(heights){
    const bars=heights.map((h,i)=>
        `<rect x="${52+i*11}" y="${78-h/2}" width="6.8" height="${h}" rx="3.4" fill="#fff"/>`
    ).join('');
    return `<svg viewBox="0 0 192 192">
        <defs>
            <radialGradient id="aura"><stop stop-color="#39386f"/><stop offset="1" stop-color="#171e3c"/></radialGradient>
            <radialGradient id="orb" cx=".35" cy=".24" r=".79"><stop stop-color="#91e5ff"/><stop offset=".45" stop-color="#6391ff"/><stop offset=".84" stop-color="#6043ed"/><stop offset="1" stop-color="#a471ff"/></radialGradient>
            <linearGradient id="rim" x1=".22" y1="0" x2=".7" y2="1"><stop stop-color="white" stop-opacity=".76"/><stop offset="1" stop-color="#84c5ff" stop-opacity="0"/></linearGradient>
        </defs>
        <rect width="192" height="192" fill="url(#aura)"/>
        <g transform="translate(14 14) scale(1.051282)">
            <circle cx="78" cy="78" r="76" fill="#837cff" opacity=".09"/>
            <circle cx="78" cy="78" r="68" fill="#848dff" opacity=".14"/>
            <circle cx="78" cy="78" r="59" fill="url(#orb)"/>
            <path d="M20 76C25 4 124-2 136 69Q88 41 66 65T20 76" fill="url(#rim)"/>
            <path d="M24 102C45 144 109 155 133 99Q105 115 82 100T24 102" fill="url(#rim)" opacity=".32"/>
            ${bars}
        </g></svg>`;
}
function render(svg,w,h,alpha=false){
    const input=svg.replace('<svg ','<svg xmlns="http://www.w3.org/2000/svg" ');
    const png=execFileSync('rsvg-convert',['-w',String(w*4),'-h',String(h*4)],{input,maxBuffer:4000000});
    const raw=execFileSync('magick',['png:-','-filter','Lanczos','-resize',w+'x'+h+'!',
        ...alpha?[]:['-background','#171e3c','-alpha','remove'],'-depth','8',alpha?'bgra:-':'rgb:-'],{input:png});
    assert.equal(raw.length,w*h*(alpha?4:3));
    if(alpha)return raw;
    const pixels=Buffer.alloc(w*h*2);
    for(let i=0;i<w*h;i++){
        const pos=i*3;
        const v=(raw[pos]>>3)<<11|(raw[pos+1]>>2)<<5|(raw[pos+2]>>3);
        pixels.writeUInt16LE(v,i*2);
    }
    return pixels;
}
const chunks=[];
for(const heights of [[15,32,44,26,13],[7,7,7,7,7],[10,16,10,16,10],[17,37,47,30,18]]){
    const frame=render(spirit(heights),192,192);
    if(!chunks.length){chunks.push(frame);continue;}
    for(let y=0;y<192;y++){
        const row=frame.subarray(384*y,384*(y+1));
        for(const [left,right] of [[0,64],[128,192],...(y<68||y>=124?[[64,128]]:[])]){
            const start=(192*y+left)*2;
            assert.deepEqual(row.subarray(left*2,right*2),chunks[0].subarray(start,start+(right-left)*2));
        }
        if(y>=68&&y<124) chunks.push(row.subarray(128,256));
    }
}
for(const key of ['back','history','mic','pause','play','end','wifi']){
    chunks.push(render(icon(key).replaceAll('currentColor','#ffffff'),20,20,true));
}
const atlas=Buffer.concat(chunks);
assert.equal(atlas.length,192*192*2+3*64*56*2+7*20*20*4);
writeFileSync(new URL('../../main/assets/voice_orb.bin',import.meta.url),atlas);
