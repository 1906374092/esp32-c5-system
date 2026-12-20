// Static RGB565 scenery and a one-channel icon atlas. No SVG parsing on the MCU.
import {readFileSync,writeFileSync} from 'node:fs';
import {execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {join} from 'node:path';
import assert from 'node:assert/strict';
const src=fileURLToPath(new URL('.',import.meta.url)),out=join(src,'../../../main/assets');
const paths=JSON.parse(readFileSync(join(src,'lines.json')));
const blocks=[],names=[];
let offset=0;
function sprite(name,data,w,h,bpp) {
    assert.equal(data.length,w*h*bpp);
    names.push('    SD_'+name.toUpperCase()+' = '+offset+',');
    blocks.push(data);offset+=data.length;
}
function svg(input,w,h) {
    const png=execFileSync('rsvg-convert',['-w',w+'','-h',h+''],{input});
    return execFileSync('magick',['png:-','-depth','8','rgba:-'],{input:png,maxBuffer:3000000});
}
function scene(name,src,w,h,crop,shade=false) {
    const data=Buffer.alloc(2*w*h);
    for(let y=0;y<h;y++)for(let x=0;x<w;x++){
        const i=(y*(shade?720:w)+x+crop)*4;
        const f=shade?(1-0.42*Math.max(0,1-y/280)-0.35*Math.max(0,(y-340)/140)):
            1-0.12*Math.max(0,1-x/300);
        let r=src[i]*f,g=src[i+1]*f,b=src[i+2]*f;
        data.writeUInt16LE((r>>3)<<11|(g>>2)<<5|(b>>3),2*(y*w+x));
    }
    sprite(name,data,w,h,2);
}
const coast=readFileSync(join(src,'coast.svg'));
scene('COAST',svg(coast,480,320),480,320,0);
scene('PORT',svg(coast,720,480),320,480,339,true);
scene('ALBUM',svg(readFileSync(join(src,'album.svg')),176,176),176,176,0);
for(const [name,d] of Object.entries(paths)){
    const style=['play','pause','prev','next'].includes(name)?'fill="white"':'fill="none" stroke="white" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"';
    const pixels=svg('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path '+style+' d="'+d+'"/></svg>',24,24);
    sprite(name,pixels.filter((_,i)=>i%4===3),24,24,1);
}
writeFileSync(join(out,'sundial.bin'),Buffer.concat(blocks));
writeFileSync(join(out,'sundial.h'),'// Generated from tools/assets/sundial/build.mjs\n#pragma once\nenum {\n'+names.join('\n')+'\n    SD_END='+offset+'\n};\n');
