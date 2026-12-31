// A TILES preset record (TP, 508 bytes), version 2; version 1 is read and upgraded.
// Verified against firmware/src/audio/presets.c.
export type Engine = 0 | 1 | 2 | 3 | 4 | 5
export const banks = ['Classic','Glass','Voice','Talk','Growl','Fold','Bits','Sweep','Organ','Neuro','Hard','Piano','Tine','Reed']
export const engines = ['Wavetable','FM','Granular','Bowed','Bubble','Piano']
export const common = ['wave','wavePressure','waveSlide','waveEnv','waveLfo','detune','width','drive','fold','cutoff','resonance','keyTrack','filterEnv','velocityOct','pressureOct','slideOct','lfoOct','attack','decay','sustain','release','modAttack','modDecay','modSustain','modRelease','lfoRate','lfoDelay','vibrato','pitchEnv','pitchEnvTime','glide','level','velocityLevel','pressureLevel','drift','reverb','delay','chorus','fxDrive','dark','crush','pump'] as const
export type Common = typeof common[number]
export const grainFields = ['size','density','jitter','spray','scan','scatter','octaveUp','octaveDown','fifth','reverse','spread','skew','sizePressure','densityPressure','sprayPressure','spraySlide','scatterSlide'] as const
export type Grain = typeof grainFields[number]
const commonRanges = [[-1,2],[-2,2],[-2,2],[-2,2],[-2,2],[0,100],[0,1],[0,8],[0,1],[0,20000],[0,1],[-1,2],[-8,8],[-8,8],[-8,8],[-8,8],[-8,8],[0,60000],[0,60000],[0,1],[0,60000],[0,60000],[0,60000],[0,1],[0,60000],[0,64],[0,10000],[0,1200],[-48,48],[0,10000],[0,10000],[0,4],[0,1],[0,2],[0,100],[0,1],[0,1],[0,1],[0,1],[0,1],[0,1],[0,1]]
const grainRanges = [[0,2000],[0,1000],[0,1],[0,1],[-8,8],[0,2400],[0,1],[0,1],[0,1],[0,1],[0,1],[0,1],[-4,4],[-4,4],[-1,1],[-1,1],[-2400,2400]]
export const extraFields = ['noise','sub','lfo2Rate','lfo2Oct','lfo2Wave','lfo2Cents','lfo2Level'] as const
export type Extra = typeof extraFields[number]
const extraRanges = [[0,1],[0,1],[0,64],[-8,8],[-2,2],[-1200,1200],[0,1]]
const clamp=(v:number,a:number,b:number)=>Math.min(b,Math.max(a,v))
// The engine's own block: grains, the DX7 voice, a bow, oscillator B or bubbles.
export const ENGINE_AT = 188
const ENGINE_BYTES = 164
const bankValid=(b:number)=>b<banks.length||(b>=16&&b<=23)
// 0 none, 1-96 those slots, 97-124 TILES's own layers, 161-208 slots 97-144.
const layerValid=(l:number)=>l<=124||(l>=161&&l<=208)
const finite=(p:Uint8Array,start:number,count:number)=>{const d=new DataView(p.buffer,p.byteOffset,p.byteLength);for(let i=0;i<count;i++)if(!Number.isFinite(d.getFloat32(start+i*4,true)))return false;return true}
const oscBValid=(p:Uint8Array)=>bankValid(p[ENGINE_AT])&&p[ENGINE_AT+1]<=3&&finite(p,ENGINE_AT+4,8)
/** A version 1 record as version 2, as the firmware reads it. */
function upgrade(p:Uint8Array){
 const q=p.slice();q[2]=2;q.fill(0,ENGINE_AT,424)
 if(p[3]===2){q.set(p.slice(188,260),ENGINE_AT);q[191]=0}
 else q.set(p.slice(260,260+ENGINE_BYTES),ENGINE_AT)
 // Wavetable sounds this app made before had an FM voice where B goes.
 if(p[3]===0&&!oscBValid(q))q.fill(0,ENGINE_AT,ENGINE_AT+ENGINE_BYTES)
 q[353]=p[191];q[358]=64 // the layer, moved by the tilt
 return q
}
/** Checks a record as the firmware does (presets.c); returns it as version 2. */
export function validate(record:Uint8Array) {
 if(record.length!==508||record[0]!==84||record[1]!==80||(record[2]!==1&&record[2]!==2)||record[3]>(record[2]===1?3:5)) throw Error('Expected a 508-byte TILES preset')
 const p=record[2]===1?upgrade(record):record
 const n=Array.from(p.slice(4,14));const end=n.indexOf(0);const chars=end<0?n:n.slice(0,end);if(!chars.length||chars.some(c=>c<32||c>126))throw Error('Invalid preset name')
 if(!bankValid(p[14])||p[15]>7||p[16]>3||p[17]>2||p[424]>1||p[19]>4||p[425]>4||!layerValid(p[353]))throw Error('Invalid preset enum')
 if(!finite(p,20,42)||!finite(p,428,7)||!finite(p,456,12))throw Error('Non-finite preset value')
 const e=ENGINE_AT
 if(p[3]===0&&!oscBValid(p))throw Error('Invalid oscillator B')
 if(p[3]===1&&!finite(p,e+156,2))throw Error('Non-finite FM parameter')
 if(p[3]===2&&(p[e]>1||p[e+1]>7||p[e+2]>127||!finite(p,e+4,17)))throw Error('Invalid grain settings')
 if(p[3]===3&&(p[e]>2||p[e+1]<1||p[e+1]>22||!finite(p,e+4,20)))throw Error('Invalid bowed settings')
 if(p[3]===4&&!finite(p,e+4,27))throw Error('Non-finite bubble parameter')
 return p
}
/** The same sound laid out as version 1, which shared/look draws from. */
export function pictureRecord(p:Uint8Array){const q=p.slice();q.set(p.slice(ENGINE_AT,ENGINE_AT+ENGINE_BYTES),260);if(q[3]>3)q[3]=0;return q}
export function name(p:Uint8Array){return String.fromCharCode(...p.slice(4,14)).replace(/\0.*$/,'')}
export function rename(p:Uint8Array,n:string){const q=p.slice();q.fill(0,4,14);q.set(Array.from(n.replace(/[^\x20-\x7e]/g,'').slice(0,10),c=>c.charCodeAt(0)),4);return q}
export function byte(p:Uint8Array,offset:number,value:number){const q=p.slice();q[offset]=value;return q}
export function f(p:Uint8Array,k:Common){return new DataView(p.buffer,p.byteOffset,p.byteLength).getFloat32(20+common.indexOf(k)*4,true)}
function write(p:Uint8Array,offset:number,v:number,range:number[]){const q=p.slice();new DataView(q.buffer).setFloat32(offset,clamp(Number.isFinite(v)?v:0,range[0],range[1]),true);return q}
export function setF(p:Uint8Array,k:Common,v:number){const i=common.indexOf(k);return write(p,20+i*4,v,commonRanges[i])}
export function g(p:Uint8Array,k:Grain){return new DataView(p.buffer,p.byteOffset,p.byteLength).getFloat32(192+grainFields.indexOf(k)*4,true)}
export function setG(p:Uint8Array,k:Grain,v:number){const i=grainFields.indexOf(k);return write(p,192+i*4,v,grainRanges[i])}
export function x(p:Uint8Array,k:Extra){return new DataView(p.buffer,p.byteOffset,p.byteLength).getFloat32(428+extraFields.indexOf(k)*4,true)}
export function setX(p:Uint8Array,k:Extra,v:number){const i=extraFields.indexOf(k);return write(p,428+i*4,v,extraRanges[i])}
export function fmDb(p:Uint8Array,slide:boolean){return new DataView(p.buffer,p.byteOffset,p.byteLength).getFloat32(ENGINE_AT+(slide?160:156),true)}
export function setFmDb(p:Uint8Array,slide:boolean,v:number){return write(p,ENGINE_AT+(slide?160:156),v,[0,24])}
// Bowed engine block: material and modes, then floats from its byte 4.
export const bowedFields = [
  {
    "key": "stiffness",
    "label": "Stiffness",
    "min": 0,
    "max": 0.01,
    "step": 0.0001,
    "unit": ""
  },
  {
    "key": "position",
    "label": "Bow position",
    "min": 0.03,
    "max": 0.5,
    "step": 0.001,
    "unit": ""
  },
  {
    "key": "positionSlide",
    "label": "Position slide",
    "min": -0.5,
    "max": 0.5,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "positionPressure",
    "label": "Position pressure",
    "min": -0.5,
    "max": 0.5,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "decay",
    "label": "Decay",
    "min": 0.05,
    "max": 30,
    "step": 0.05,
    "unit": " s"
  },
  {
    "key": "brightness",
    "label": "Brightness",
    "min": 0,
    "max": 1,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "force",
    "label": "Bow force",
    "min": 0,
    "max": 1,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "forcePressure",
    "label": "Force pressure",
    "min": -1,
    "max": 1,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "speed",
    "label": "Bow speed",
    "min": 0,
    "max": 1,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "speedPressure",
    "label": "Speed pressure",
    "min": -1,
    "max": 1,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "noise",
    "label": "Rosin noise",
    "min": 0,
    "max": 1,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "bodyHz",
    "label": "Body frequency",
    "min": 20,
    "max": 12000,
    "step": 1,
    "unit": " Hz"
  },
  {
    "key": "bodyRes",
    "label": "Body resonance",
    "min": 0,
    "max": 1,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "bodyMix",
    "label": "Body mix",
    "min": 0,
    "max": 2,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "pulse",
    "label": "Pulse",
    "min": 0,
    "max": 1,
    "step": 0.01,
    "unit": ""
  },
  {
    "key": "pulsePressure",
    "label": "Pulse pressure",
    "min": 0,
    "max": 16,
    "step": 0.1,
    "unit": ""
  },
  {
    "key": "pulseSlide",
    "label": "Pulse slide",
    "min": 0,
    "max": 16,
    "step": 0.1,
    "unit": ""
  },
  {
    "key": "attack",
    "label": "Bow attack",
    "min": 0,
    "max": 10000,
    "step": 10,
    "unit": " ms"
  },
  {
    "key": "release",
    "label": "Bow release",
    "min": 0,
    "max": 20000,
    "step": 10,
    "unit": " ms"
  }
] as const
export type BowedField = typeof bowedFields[number]['key']
export function bowedValue(p:Uint8Array,k:BowedField){return new DataView(p.buffer,p.byteOffset,p.byteLength).getFloat32(ENGINE_AT+4+bowedFields.findIndex(v=>v.key===k)*4,true)}
export function setBowedValue(p:Uint8Array,k:BowedField,v:number){const i=bowedFields.findIndex(x=>x.key===k);const {min,max}=bowedFields[i];return write(p,ENGINE_AT+4+i*4,v,[min,max])}
export function crc32(p:Uint8Array){let c=0xffffffff;for(const b of p){c^=b;for(let j=0;j<8;j++)c=(c>>>1)^((c&1)?0xedb88320:0)}return ((c^0xffffffff)>>>0).toString(16).padStart(8,'0')}
export function parseRecord(lines:string[]){if(lines[0]!=='bytes=508'||lines.slice(1).some(l=>!/^([0-9a-f]{2})+$/i.test(l)))throw Error(lines[0]||'Invalid PRESET GET response');const h=lines.slice(1).join('');return validate(Uint8Array.from(h.match(/../g)||[],v=>parseInt(v,16)))}
/** A new sound; bubbles and the piano are made on TILES, so those start a wavetable. */
export function makePreset(like:Engine){const engine=like>3?0:like;let p=new Uint8Array(508);p.set([84,80,2,engine]);p=rename(p,['Init Wave','Init FM','Init Grain','Init Bow'][engine]);p[15]=1;p[358]=64;
 const defaults:Partial<Record<Common,number>>={wave:.4,width:.5,cutoff:6500,resonance:.15,keyTrack:.2,attack:20,decay:400,sustain:.65,release:600,modAttack:20,modDecay:400,modSustain:.1,modRelease:300,lfoRate:2,level:.35,velocityLevel:.7,pressureOct:1.5,waveSlide:.3,reverb:.18};for(const [k,v] of Object.entries(defaults))p=setF(p,k as Common,v)
 p=setX(p,'lfo2Rate',.5);if(engine===2){p[ENGINE_AT+2]=60;for(const [k,v] of Object.entries({size:100,density:18,spray:.25,spread:.7,scatter:12,skew:.5}))p=setG(p,k as Grain,v)}
 if(engine===3){p[ENGINE_AT]=0;p[ENGINE_AT+1]=22;const values=[.0002,.13,0,0,3,.55,.5,.3,.5,.12,.15,280,.55,.6,.35,8,8,60,180];bowedFields.forEach(({key},i)=>{p=setBowedValue(p,key,values[i])});return p}
 if(engine!==1)return p
 // DX7 unpacked voice: initialize six operators, algorithm 32 (all carriers).
 for(let op=0;op<6;op++){const o=ENGINE_AT+op*21;p.set([90,55,35,55,99,75,70,0,39,0,0,0,0,0,0,0,op===5?90:0,0,1,0,7],o)}
 p.set([99,99,99,99,50,50,50,50,31,0,1,35,0,0,0,1,0,0,24],ENGINE_AT+126);p.set(Array.from('Init FM   ',c=>c.charCodeAt(0)),ENGINE_AT+145);return p
}
export function download(p:Uint8Array){const a=document.createElement('a');const copy=new Uint8Array(p);a.href=URL.createObjectURL(new Blob([copy.buffer],{type:'application/octet-stream'}));a.download=`${name(p).trim().replace(/[^a-z0-9_-]/gi,'_')||'preset'}.tiles-preset`;a.click();setTimeout(()=>URL.revokeObjectURL(a.href),1000)}
