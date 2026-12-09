/* Experimental stereo, polyphonic synth. This file runs in AudioWorkletGlobalScope. */
const TAU=2*Math.PI, clamp=(v,a=0,b=1)=>Math.max(a,Math.min(b,v));
const wrap=x=>x-Math.floor(x), hz=n=>440*2**((n-69)/12);
const TABLE=1024;
// Octave-banded tables: sine, triangle, saw, square. Crossfade adjacent frames.
const tables=Array.from({length:10},(_,b)=>Array.from({length:4},(_,shape)=>{
 const a=new Float32Array(TABLE+1), max=Math.min(64,2**b);
 for(let i=0;i<TABLE;i++){const p=TAU*i/TABLE;let y=0;for(let h=1;h<=max;h++){
  if(shape===0){if(h===1)y=Math.sin(p);break;}
  if(shape===1&&h%2)y+=Math.sin(p*h)*((h%4===1?1:-1)/(h*h))*0.81;
  if(shape===2)y+=Math.sin(p*h)/h*0.62;
  if(shape===3&&h%2)y+=Math.sin(p*h)/h*1.15;
 }a[i]=y;}a[TABLE]=a[0];return a;
}));
const read=(a,p)=>{const x=wrap(p)*TABLE,i=x|0;return a[i]+(a[i+1]-a[i])*(x-i)};
const builtIn=Float32Array.from({length:8192},(_,i)=>{const p=TAU*i/256;return (Math.sin(p)+.4*Math.sin(p*2.01)+.22*Math.sin(p*3.02))*(.55+.3*Math.sin(TAU*i/8192))*.55;});
function envelope(s,p,gate,dt){
 if(!gate&&s.stage!==3){s.stage=3;s.from=s.value;s.time=0;}
 s.time+=dt;
 if(s.stage===0){s.value=Math.min(1,s.time/Math.max(.001,p.attack));if(s.value>=1){s.stage=1;s.time=0;}}
 else if(s.stage===1){const t=Math.min(1,s.time/Math.max(.001,p.decay));s.value=1+(p.sustain-1)*t;if(t>=1)s.stage=2;}
 else if(s.stage===2)s.value=p.sustain;
 else s.value=s.from*Math.max(0,1-s.time/Math.max(.005,p.release));
 return s.value;
}
function envState(){return {stage:0,time:0,value:0,from:0};}
function sourceState(){return {phase:0,mod:0,last:0,uni:[0,.33,.67],grainClock:0,grains:[],delay:new Float32Array(8192),di:0,loss:0,seed:12345};}
function random(s){s.seed=(Math.imul(s.seed,1664525)+1013904223)>>>0;return s.seed/4294967296;}
function engine(s,v,freq,p,dt,sample){
 const kind=v.engine;const a=p[0],b=p[1],c=p[2],d=p[3];
 if(kind==='Wavetable'){
  const count=1+Math.round(b*2);let y=0;const frame=clamp(a)*3,lo=Math.min(2,frame|0),mix=frame-lo;
  for(let i=0;i<count;i++){const ff=freq*2**(((i-(count-1)/2)*c*35)/1200);s.uni[i]=wrap(s.uni[i]+ff*dt);const band=clamp(Math.floor(Math.log2(Math.max(1,.45/(dt*ff)))),0,9)|0;const t=tables[band];y+=read(t[lo],s.uni[i])*(1-mix)+read(t[lo+1],s.uni[i])*mix;}
  y/=count;return Math.tanh(y*(1+8*d));
 }
 if(kind==='FM'){
  s.phase=wrap(s.phase+freq*dt);s.mod=wrap(s.mod+freq*(.5+Math.round(a*15)/2)*dt);
  const m=Math.sin(TAU*s.mod+s.last*c*3);s.last=m;
  return Math.sin(TAU*s.phase+m*b*10+d*Math.sin(TAU*s.phase*2));
 }
 if(kind==='Granular'){
  const size=.025+a*.25, density=4+b*52;
  s.grainClock-=dt;
  if(s.grainClock<=0){s.grainClock+=1/density;if(s.grains.length<20){const pos=clamp(c+(random(s)-.5)*d*.6);s.grains.push({age:0,duration:size,pos:pos*(sample.length-1),speed:freq/ (sampleRate/256) * 2**((random(s)-.5)*d*.25)});}}
  let y=0;for(let j=s.grains.length-1;j>=0;j--){const q=s.grains[j],t=q.age/q.duration;if(t>=1){s.grains.splice(j,1);continue;}const ix=((q.pos%sample.length)+sample.length)%sample.length,ii=ix|0;const val=sample[ii]+(sample[(ii+1)%sample.length]-sample[ii])*(ix-ii);y+=val*(.5-.5*Math.cos(TAU*t));q.age+=dt;q.pos+=q.speed;}
  return y/Math.max(1,density*size*.5);
 }
 // Bowed-string-inspired driven waveguide: periodic stick-slip, lossy fractional delay.
 s.phase=wrap(s.phase+freq*dt);const period=clamp(sampleRate/freq,2,s.delay.length-2),ri=(s.di-period+s.delay.length)%s.delay.length,i=ri|0;
 const reflected=s.delay[i]+(s.delay[(i+1)%s.delay.length]-s.delay[i])*(ri-i);
 s.loss+=(reflected-s.loss)*(.08+.82*c);
 const stick=Math.tanh((.5-s.phase)*(2+16*a));
 const excitation=(stick*.13+(random(s)-.5)*.008)*(.2+.8*b);
 s.delay[s.di]=clamp(s.loss*(.89-.35*d)+excitation,-1,1);s.di=(s.di+1)%s.delay.length;
 const raw=reflected*.8+excitation; s.last+=(raw-s.last)*.002;
 return clamp((raw-s.last)*2,-1,1);
}
// Pre-filter sound recipes; each note/source owns its processing state.
function algorithmState(kind){return {kind,age:0,phase:0,phase2:0,held:0,clock:0,gate:0,dc:0,di:0,buffer:new Float32Array(Math.ceil(sampleRate*.20)+2)};}
function algorithmTap(a,seconds){const size=a.buffer.length,pos=(a.di-clamp(seconds*sampleRate,1,size-2)+size)%size,i=pos|0;return a.buffer[i]+(a.buffer[(i+1)%size]-a.buffer[i])*(pos-i);}
function algorithmSample(s,x,freq,dt,config,amount){
 if(!config?.enabled){s.algorithm=null;return x;}
 if(!s.algorithm||s.algorithm.kind!==config.kind)s.algorithm=algorithmState(config.kind);
 const a=s.algorithm;a.age+=dt;let wet=x,write=x;
 switch(config.kind){
 case 'Bloom': {
  const swell=1-Math.exp(-a.age*2.2),d1=algorithmTap(a,.026+.009*Math.sin(TAU*a.age*.21)),d2=algorithmTap(a,.051+.013*Math.sin(TAU*a.age*.33+1)),d3=algorithmTap(a,.088+.015*Math.sin(TAU*a.age*.14+2));
  wet=x*(1-.68*swell)+swell*(.39*d1+.34*d2+.28*d3);write=x+.26*d3;break;}
 case 'Prism': {
  a.phase=wrap(a.phase+Math.min(freq*1.5,sampleRate*.2)*dt);a.phase2=wrap(a.phase2+Math.min(freq*2.01,sampleRate*.2)*dt);
  const drift=.5+.5*Math.sin(TAU*a.age*.29),ring=x*(.65*Math.sin(TAU*a.phase)+.35*Math.sin(TAU*a.phase2));
  wet=.28*x+.72*Math.sin(ring*(2+2*drift));break;}
 case 'Resonance': {
  const d1=algorithmTap(a,1/Math.max(10,freq)),d2=algorithmTap(a,1/Math.max(10,freq*1.5));
  write=Math.tanh(x*.45+.51*d1+.32*d2);wet=.24*x+.48*d1+.38*d2;break;}
 case 'Pulse': {
  const step=Math.floor(a.age*5.5)%8,target=([1,.18,.7,.08,.9,.35,.1,.6][step])*(.65+.35*Math.sin(TAU*a.age*.7)**2);
  a.gate+=(target-a.gate)*Math.min(1,dt*170);const echo=algorithmTap(a,.136);write=x*a.gate+.28*echo;wet=x*a.gate+.38*echo;break;}
 case 'Fracture': {
  a.clock-=dt;if(a.clock<=0){a.clock+=1/(1100+900*(.5+.5*Math.sin(TAU*a.age*.47)));a.held=Math.round(clamp(x,-1,1)*24)/24;}
  const step=Math.floor(a.age*8)%9,target=step===2||step===6?0:step===4?.35:1;
  a.gate+=(target-a.gate)*Math.min(1,dt*250);wet=a.held*a.gate*.8;break;}
 }
 a.buffer[a.di]=clamp(write,-2,2);a.di=(a.di+1)%a.buffer.length;
 // Remove DC from nonlinear recipes without changing the dry signal.
 if(config.kind==='Prism'||config.kind==='Fracture'){a.dc+=(wet-a.dc)*Math.min(1,dt*40);wet-=a.dc;}
 return x+(clamp(wet,-1.5,1.5)-x)*clamp(amount);
}
// Two independent stereo TPT state-variable filters per source per note.
function filterSample(x,state,c,g,k,mode,drive){
 if(drive>0)x=Math.tanh(x*(1+drive*7))/(1+drive*2);
 const v1=(state[0][c]+g*(x-state[1][c]))/(1+g*(g+k)),v2=state[1][c]+g*v1;
 state[0][c]=2*v1-state[0][c];state[1][c]=2*v2-state[1][c];
 return mode==='Highpass'?x-k*v1-v2:mode==='Bandpass'?k*v1:v2;
}
// Each source has its own two-stage filter chain; noise remains fully filtered.
function filterPath(x,states,c,settings,slot){
 for(let f=0;f<2;f++){
  const state=states[f],v=settings[f];
  if(!v.enabled){state[0][c]=state[1][c]=0;continue;}
  const wet=slot===0?v.voice1:slot===1?v.voice2:1;
  const y=filterSample(x,state,c,v.g,v.k,v.mode,v.drive);
  x+=(y-x)*wet;
 }
 return x;
}
class LayeredProcessor extends AudioWorkletProcessor {
 constructor(){super();this.patch=null;this.notes=new Map();this.time=0;this.sample=builtIn;this.delayL=new Float32Array(Math.ceil(sampleRate*1.6));this.delayR=new Float32Array(this.delayL.length);this.di=0;this.master=0;this.meter=0;this.counter=0;this.held=new Map();this.seqMode="off";this.nextStep=0;this.step=0;this.generated=null;this.genId=-1;this.gateUntil=0;this.noiseSeed=7341;this.lfoPhase=[0,0];this.spaceL=new Float32Array(Math.ceil(sampleRate*.2));this.spaceR=new Float32Array(this.spaceL.length);this.spaceIndex=0;
  this.port.onmessage=({data:m})=>{
   if(m.type==='patch'){this.patch=m.patch;this.syncSequence();}
   else if(m.type==='panic'){this.notes.clear();this.held.clear();this.generated=null;this.step=0;this.nextStep=this.time;this.delayL.fill(0);this.delayR.fill(0);this.spaceL.fill(0);this.spaceR.fill(0);}
   else if(m.type==='sample')this.sample=m.sample?.length?m.sample:builtIn;
   else if(m.type==='on'){const empty=this.held.size===0;this.held.set(m.id,{note:m.note,vel:m.vel,pressure:0});if(this.seqMode==='off')this.trigger(m.id,m.note,m.vel);else if(empty){this.step=0;this.nextStep=this.time;}}
   else if(m.type==='off'){this.held.delete(m.id);this.release(m.id);if(this.generated?.source===m.id)this.releaseGenerated();}
   else if(m.type==='pressure'){const h=this.held.get(m.id);if(h)h.pressure=clamp(m.value);const n=this.notes.get(m.id);if(n)n.pressure=clamp(m.value);if(this.generated?.source===m.id){const g=this.notes.get(this.generated.id);if(g)g.pressure=clamp(m.value);}}
  };
 }
 trigger(id,note,vel,pressure=0){if(this.notes.size>=12&&!this.notes.has(id))this.notes.delete(this.notes.keys().next().value);this.notes.set(id,{note,vel,pressure,gate:true,amp:envState(),env:envState(),gateAmp:0,sources:new Map(),filters:Array.from({length:3},()=>Array.from({length:2},()=>[[0,0],[0,0]])),filterSettings:[{},{}],age:0,releaseAge:0});}
 release(id){const n=this.notes.get(id);if(n)n.gate=false;}
 releaseGenerated(){if(this.generated){this.release(this.generated.id);this.generated=null;}}
 syncSequence(){const mode=this.patch?.seq?.enabled?this.patch.seq.mode:'off';if(mode===this.seqMode)return;this.releaseGenerated();for(const id of this.held.keys())this.release(id);this.seqMode=mode;this.step=0;this.nextStep=this.time;if(mode==='off')for(const [id,h] of this.held)this.trigger(id,h.note,h.vel,h.pressure);}
 sequenceTick(){if(this.seqMode==='off')return;if(this.generated&&this.time>=this.gateUntil)this.releaseGenerated();if(!this.held.size||this.time<this.nextStep)return;const seq=this.patch.seq,interval=30/clamp(seq.bpm,40,240);this.nextStep=this.time+interval;this.releaseGenerated();const ordered=[...this.held.entries()].sort((a,b)=>a[1].note-b[1].note),index=this.step++;if(this.seqMode==='Sequence'&&!seq.pattern[index%8])return;const [source,h]=ordered[this.seqMode==='Arp'?index%ordered.length:0],pitch=h.note+(this.seqMode==='Sequence'?seq.steps[index%8]:0),id=this.genId--;this.trigger(id,clamp(pitch,0,127),h.vel,h.pressure);this.generated={source,id};this.gateUntil=this.time+interval*seq.gate;}
 process(_inputs,outputs){const out=outputs[0];if(!out?.[0])return true;const left=out[0],right=out[1]||left,p=this.patch;if(!p)return true;
 const dt=1/sampleRate,solo=p.voices.some(v=>v.enabled&&!v.mute&&v.solo),routes=p.matrix.enabled?p.routes.filter(r=>r.enabled):[],activeCount=p.voices.filter(x=>x.enabled&&!x.mute&&(!solo||x.solo)).length;
 // Cache each note's modulation at control rate; update per sample envelopes and audio.
 for(let i=0;i<left.length;i++){
  this.time+=dt;this.sequenceTick();let l=0,r=0;
  const lfos=p.lfos.map((x,j)=>{const ph=this.lfoPhase[j]=wrap(this.lfoPhase[j]+dt*x.rate);if(!x.enabled)return 0;return x.wave==='Triangle'?1-4*Math.abs(ph-.5):x.wave==='Square'?(ph<.5?1:-1):x.wave==='Saw'?2*ph-1:Math.sin(TAU*ph);});
  for(const [id,n] of this.notes){n.age+=dt;if(!n.gate)n.releaseAge+=dt;
   const ae=envelope(n.amp,p.amp,n.gate,dt),fe=envelope(n.env,p.env,n.gate,dt);n.gateAmp+=(Number(n.gate)-n.gateAmp)*Math.min(1,dt*180);
   const amp=p.amp.enabled?ae:n.gateAmp;
   if(!n.gate&&(amp<.0001||n.releaseAge>15)){this.notes.delete(id);continue;}
   if(i%16===0||!n.mod){n.mod={};n.cache=new Map();for(const route of routes){const src=route.source;let val=src==='LFO 1'?lfos[0]:src==='LFO 2'?lfos[1]:src==='Filter Env'?(p.env.enabled?fe:0):src==='Amp Env'?(p.amp.enabled?ae:0):src==='Velocity'?n.vel:src==='Pressure'?n.pressure:0;n.mod[route.target]=(n.mod[route.target]||0)+val*route.amount;}}
   const mod=n.mod;let nl=0,nr=0;
   for(let f=0;f<2;f++){
    const filter=f===0?p.filter:p.filter2,v=n.filterSettings[f];v.enabled=filter.enabled;
    if(!v.enabled)continue;
    const suffix=f===0?'':'2',cutoff=clamp(filter.cutoff*2**((p.env.enabled?fe*p.env.amount*5:0)+(mod['cutoff'+suffix]||0)*5),25,sampleRate*.42);
    v.g=Math.tan(Math.PI*cutoff/sampleRate);v.k=1/(.5+clamp(filter.resonance+(mod['resonance'+suffix]||0))*5);v.mode=filter.mode;v.drive=filter.drive;v.voice1=clamp(filter.voice1??1);v.voice2=clamp(filter.voice2??1);
   }
   for(let slot=0;slot<p.voices.length;slot++){const v=p.voices[slot],states=n.filters[slot];if(!v.enabled||v.mute||(solo&&!v.solo)){for(const state of states)state[0][0]=state[0][1]=state[1][0]=state[1][1]=0;continue;}
    let s=n.sources.get(v.id);if(!s||s.kind!==v.engine){s=sourceState();s.kind=v.engine;n.sources.set(v.id,s);}
    let cv=n.cache.get(v.id);if(!cv){const prefix=v.id+':',params=v.params[v.engine].map((x,j)=>clamp(x+(mod[prefix+'p'+j]||0)));const pitch=v.transpose+v.detune/100+(mod[prefix+'pitch']||0)*12;const gain=clamp((p.mixer.enabled?v.level:1/Math.max(1,activeCount))+(p.mixer.enabled?(mod[prefix+'level']||0):0));const pan=clamp((p.mixer.enabled?v.pan:0)+(p.mixer.enabled?(mod[prefix+'pan']||0):0),-1,1),angle=(pan+1)*Math.PI/4;cv={params,freq:clamp(hz(n.note+pitch),10,sampleRate*.2),l:gain*Math.cos(angle),r:gain*Math.sin(angle)};n.cache.set(v.id,cv);}
    const dry=engine(s,v,cv.freq,cv.params,dt,this.sample),alg=p.algorithm,amount=slot===0?(alg?.voice1??0)+(mod.algorithm1||0):(alg?.voice2??0)+(mod.algorithm2||0),y=algorithmSample(s,dry,cv.freq,dt,alg,amount);nl+=filterPath(y*cv.l,states,0,n.filterSettings,slot);nr+=filterPath(y*cv.r,states,1,n.filterSettings,slot);
   }
   const noiseStates=n.filters[2];let noise=0,noiseActive=false;
   if(p.mixer.enabled&&!solo){const level=clamp(p.mixer.noise+(mod.noise||0));if(level>0){noiseActive=true;this.noiseSeed=(Math.imul(this.noiseSeed,1664525)+1013904223)>>>0;noise=(this.noiseSeed/2147483648-1)*level*.707;}}
   if(noiseActive){nl+=filterPath(noise,noiseStates,0,n.filterSettings,2);nr+=filterPath(noise,noiseStates,1,n.filterSettings,2);}else{for(const state of noiseStates)state[0][0]=state[0][1]=state[1][0]=state[1][1]=0;}
   const gain=amp*n.vel*clamp(1+(mod.amp||0),0,2)*.22;l+=nl*gain;r+=nr*gain;
  }
  const delaySamples=Math.max(1,Math.min(this.delayL.length-1,Math.round(p.fx.time*sampleRate))),di=(this.di-delaySamples+this.delayL.length)%this.delayL.length,dl=this.delayL[di],dr=this.delayR[di];
  this.delayL[this.di]=p.fx.enabled?clamp(l+dr*p.fx.feedback,-3,3):0;this.delayR[this.di]=p.fx.enabled?clamp(r+dl*p.fx.feedback,-3,3):0;this.di=(this.di+1)%this.delayL.length;
  if(p.fx.enabled){l=l*(1-p.fx.mix)+dl*p.fx.mix;r=r*(1-p.fx.mix)+dr*p.fx.mix;}
  // Lightweight stereo chorus/ensemble and feedback ambience, independent of delay mix.
  const size=this.spaceL.length,ix=this.spaceIndex,readTap=(buf,seconds)=>{const pos=(ix-seconds*sampleRate+size)%size,j=pos|0;return buf[j]+(buf[(j+1)%size]-buf[j])*(pos-j);};
  if(p.fx.enabled){const e=p.fx.ensemble,rv=p.fx.reverb,cl=readTap(this.spaceL,.018+.004*Math.sin(TAU*this.time*.31)),cr=readTap(this.spaceR,.021+.004*Math.sin(TAU*this.time*.37+1)),rl=(readTap(this.spaceL,.053)+readTap(this.spaceR,.079))*.5,rr=(readTap(this.spaceR,.061)+readTap(this.spaceL,.097))*.5;this.spaceL[ix]=clamp(l+rr*.65*rv,-3,3);this.spaceR[ix]=clamp(r+rl*.65*rv,-3,3);l=l*(1-e*.35)+cl*e*.35+rl*rv*.5;r=r*(1-e*.35)+cr*e*.35+rr*rv*.5;}else{this.spaceL[ix]=0;this.spaceR[ix]=0;}this.spaceIndex=(ix+1)%size;
  this.master+=(p.master-this.master)*.002;left[i]=Math.tanh(l*this.master);right[i]=Math.tanh(r*this.master);this.meter=Math.max(this.meter*.999,Math.abs(left[i]),Math.abs(right[i]));
 }
 if(++this.counter>=16){this.counter=0;this.port.postMessage({type:'meter',level:this.meter,notes:this.notes.size});}return true;
 }
}
registerProcessor('sentia-layered',LayeredProcessor);
