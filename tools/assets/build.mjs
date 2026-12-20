// Static build tools only. No converters or source artwork are needed on the ESP32.
import { readFileSync, readdirSync, writeFileSync, mkdtempSync, rmSync, existsSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { dirname, resolve, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { tmpdir } from 'node:os';
import assert from 'node:assert/strict';

const here = dirname(fileURLToPath(import.meta.url));
const main = resolve(here, '../../main');
const dest = join(main, 'assets');
function emit(file, data) {
    const path = join(dest, file);
    if (!existsSync(path) || !readFileSync(path).equals(Buffer.from(data))) writeFileSync(path, data);
}
const cmd = (prog, args, input) => execFileSync(prog, args, { input, maxBuffer: 16777216 });
const magick = (args, input) => cmd('magick', args, input);
const mode = process.argv[2] ?? 'all';
assert(['all', 'images', 'fonts'].includes(mode), 'Use all, images or fonts');
if (mode !== 'fonts') {
    const svg = cmd('rsvg-convert', ['--zoom', '4', join(here, 'icons.svg')]);
    const icons = magick(['png:-','-filter','Lanczos','-resize','50x500!', '-depth','8','bgra:-'], svg);
    assert.equal(icons.length, 100000);
    for (let i=0; i<10; i++) {
        assert.equal(icons[10000*i+3],0);
        assert.equal(icons[10000*i+4*(25*50+25)+3],255);
    }
    // Low-frequency redraws can still touch every object in each LCD strip.
    // These controls have no dynamic content, so flatten them once at build time.
    const glyph=(side,inner)=>{
        const doc='<svg xmlns="http://www.w3.org/2000/svg" width="'+side+'" height="'+side+'" viewBox="0 0 '+side+' '+side+'">'+inner+'</svg>';
        const raster=cmd('rsvg-convert',['--zoom','4'],doc);
        const bytes=magick(['png:-','-filter','Lanczos','-resize',side+'x'+side+'!', '-depth','8','bgra:-'],raster);
        assert.equal(bytes.length,side*side*4);
        return bytes;
    };
    const repeat=(n,make)=>Array.from({length:n},(_,i)=>make(i)).join('');
    const library=glyph(50,'<rect width="50" height="50" rx="14" fill="#3268eb"/>'+repeat(4,i=>
        '<rect x="'+(10+i%2*17)+'" y="'+(10+(i>>1)*17)+'" width="13" height="13" rx="4" fill="white"/>'));
    const clock=glyph(50,'<rect width="50" height="50" rx="14" fill="#283651"/><circle cx="25" cy="25" r="19" fill="#edf3ff"/>'+
        repeat(12,i=>'<path transform="rotate('+30*i+' 25 25)" stroke="#486183" stroke-width="1.6" d="M25 8v3"/>')+
        '<path fill="none" stroke="#142344" stroke-width="2.7" stroke-linecap="round" d="m17 20 8 5 10-7"/><circle cx="25" cy="25" r="2" fill="#ff7532"/>');
    const all=glyph(20,repeat(9,i=>'<rect x="'+(1+i%3*7)+'" y="'+(1+Math.floor(i/3)*7)+'" width="4" height="4" fill="white" rx="1"/>'));
    const tasks=glyph(20,'<g fill="none" stroke="white" stroke-width="1.85" stroke-linecap="round"><path d="M5 2h11q3 0 3 3v9"/><rect x="1" y="6" width="14" height="12" rx="3"/></g>');
    emit('icons.bin',Buffer.concat([icons,library,clock,all,tasks]));

    const coffee=readFileSync(join(here,'coffee.webp'));
    const artwork=readFileSync(join(here,'daybreak.svg'),'utf8');
    const pieces=[];
    // Keep the two native desktop orientations. Extra scenes are 2x pixel-doubled by builtin().
    const names=['scenery','pines','nocturne','coffee'];
    for (const [style,name] of names.entries()) for (const portrait of [false,true]) {
        const w=(portrait?320:480)/(style?2:1), h=(portrait?480:320)/(style?2:1);
        const pixels=Buffer.alloc(w*h*2);
        if (name==='coffee') {
            // Preserve the v3 photo, crop, and tone curve.
            const photo=magick(['webp:-','-resize',w+'x'+h+'^','-gravity','center','-extent',w+'x'+h,'-depth','8','rgb:-'],coffee);
            for(let y=0;y<h;y++)for(let x=0;x<w;x++){
                const i=y*w+x, k=.12+.5*Math.max(0,(y/h-.45)/.55)+.24*Math.max(0,.6-x/w);
                const [r,g,b]=[2,12,36].map((v,c)=>Math.round(photo[3*i+c]+(v-photo[3*i+c])*k));
                pixels.writeUInt16LE(((r>>3)<<11)|((g>>2)<<5)|(b>>3),2*i);
            }
        } else {
            const moon=portrait&&name==='nocturne';
            const wash=moon?'night-port':portrait?'port':'land';
            const src=artwork.replace('width="600" height="400"',`width="${w}" height="${h}"`)
                .replace('href="#ds-scenery"',`href="#ds-${name}"`)
                .replace('href="#wash-land"',`href="#wash-${wash}"`)
                .replace('id="moon"',moon?'transform="translate(120 107) scale(.7)"':'id="moon"');
            const png=cmd('rsvg-convert',['--zoom','3'],src);
            const rgb=magick(['png:-','-filter','Lanczos','-resize',w+'x'+h+'!','-depth','8','rgb:-'],png);
            assert.equal(rgb.length,w*h*3);
            // Ordered quantization keeps soft skies smooth on a 16-bit display.
            const bayer=[0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5];
            for(let y=0;y<h;y++)for(let x=0;x<w;x++){
                const i=y*w+x, d=(bayer[4*(y&3)+(x&3)]-7.5)/(style?32:16);
                const r=Math.round(rgb[3*i]*31/255+d),g=Math.round(rgb[3*i+1]*63/255+d),b=Math.round(rgb[3*i+2]*31/255+d);
                pixels.writeUInt16LE((r<<11)|(g<<5)|b,2*i);
            }
        }
        if(style) pieces.push(pixels);
        else emit(portrait?'lake_port.bin':'lake_land.bin',pixels);
    }
    assert.equal(pieces.reduce((n,p)=>n+p.length,0),460800);
    emit('scenes.bin',Buffer.concat(pieces));
    console.log('Images: 12 icons, 2 navigation glyphs, 4 wallpaper pairs.');
}
if (mode !== 'images') {
    const font=process.env.QG_FONT;
    assert(font, 'Set QG_FONT to NotoSansSC-Medium.otf. See README.md.');
    const hash=createHash('sha256').update(readFileSync(font)).digest('hex');
    assert.equal(hash,'7633f5a016d4dd95e685a69633d818aabc4644c4b08e26bd35b1b30c45ed5dda');
    const seed=readFileSync(join(here, 'symbols.txt'),'utf8');
    let strings='计算器退格不能除以零超出范围±÷×‹四则运算与百分比';
    for(const file of readdirSync(main).filter(f=>f!=='phone_page.h' && /\.(c|cpp|h|hpp|inc)$/.test(f))) {
        const s=readFileSync(join(main,file),'utf8');
        for(const m of s.matchAll(/"(?:[^"\\\n]|\\.)*"/g)) strings+=m[0];
    }
    for(const file of ['calculator/calculator.c','service_demo/service_demo.c','mac_control/control.c']) {
        const sample=readFileSync(join(main,'../apps',file),'utf8');
        for(const m of sample.matchAll(/"(?:[^"\\\n]|\\.)*"/g)) strings+=m[0];
    }
    const chars=[...new Set([...(strings+seed)].filter(c=>c.codePointAt(0)>=128))].sort();
    const temp=mkdtempSync(join(tmpdir(),'qg-glyphs-'));
    try {
        const decode=new TextDecoder('gb18030');
        const han=new Set();
        for(let i=0xb0;i<=0xf7;i++) for(let j=0xa1;j<=0xfe;j++) {
            const c=decode.decode(Uint8Array.of(i,j));
            if(c>='\u4e00' && c<='\u9fff') han.add(c);
        }
        for(const c of '，。「」！？：；、（）《》—…【】“”‘’') han.add(c);
        const fallback=join(temp,'qg_han.c');
        cmd(process.env.LV_FONT_CONV??'lv_font_conv',['--font',font,'--size','16','--bpp','2',
            '--no-compress','--no-kerning','--format','lvgl','--lv-include','lvgl.h',
            '--symbols',[...han].join(''),'-o',fallback]);
        emit('qg_han.c',readFileSync(fallback,'utf8').replace(/^ \* Opts: .*$/m,' * Noto Sans SC Medium. OFL 1.1. See OFL.txt.'));
        for(const size of [90,124]){
            const filename='qg_'+size+'.c', out=join(temp,filename);
            cmd(process.env.LV_FONT_CONV??'lv_font_conv',['--font',font,'--size',String(size),'--bpp','4',
                '--no-compress','--no-kerning','--format','lvgl','--lv-include','lvgl.h','--symbols','0123456789:-','-o',out]);
            emit(filename,(readFileSync(out,'utf8').trimEnd()+'\n').replace(/^ \* Opts: .*$/m,' * Noto Sans SC Medium. OFL 1.1. See OFL.txt.'));
        }
        for(const size of [14,18,24]) {
            const filename='qg_'+size+'.c', out=join(temp,filename);
            cmd(process.env.LV_FONT_CONV??'lv_font_conv', ['--font',font,'--size',String(size),'--bpp','4',
                '--no-compress','--no-kerning','--format','lvgl','--lv-include','lvgl.h',
                '-r','0x20-0x7e','--symbols',chars.join(''),'-o',out]);
            let c=readFileSync(out,'utf8');
            const included=new Set([...c.matchAll(/\/\* U\+([0-9A-Fa-f]+)/g)].map(v=>parseInt(v[1],16)));
            const missing=chars.filter(v=>!included.has(v.codePointAt(0)));
            assert(!missing.length, 'Missing glyphs: '+missing.join(''));
            for (let cp = 32; cp <= 126; cp++) assert(included.has(cp), 'Missing ASCII: '+cp);
            c=c.replace(/^ \* Opts: .*$/m, ' * Noto Sans SC Medium © 2014-2021 Adobe. OFL 1.1. See OFL.txt and tools/assets/build.mjs.');
            c=c.replace(/\.fallback = NULL/g,'.fallback = &qg_han').replace('/*Initialize a public general font descriptor*/','LV_FONT_DECLARE(qg_han)');
            emit(filename,c);
            console.log(filename, included.size, 'glyphs',c.match(/\.line_height = [0-9]+/)[0]);
        }
    } finally {
        rmSync(temp,{force:true,recursive:true});
    }
}
