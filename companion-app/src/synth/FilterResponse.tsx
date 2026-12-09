import { useId } from 'react'

// Illustrative small-signal response, not a measurement of firmware DSP.
export function FilterResponse({type,cutoff,resonance}:{type:number;cutoff:number;resonance:number}) {
 const id=useId().replace(/:/g,'');
 const W=480,H=138,L=34,R=12,T=12,B=24;
 const pw=W-L-R,ph=H-T-B;
 const x=(hz:number)=>L+Math.log(hz/20)/Math.log(1000)*pw;
 const y=(db:number)=>T+(18-Math.max(-48,Math.min(18,db)))/66*ph;
 const fc=Math.max(20,Math.min(20000,cutoff));
 const q=.707+Math.max(0,Math.min(1,resonance))*9;
 const points=Array.from({length:181},(_,i)=>{
  const hz=20*1000**(i/180),r=hz/fc;
  const den=Math.hypot(1-r*r,r/q);
  const mag=type===1?r/q/den:type===2?r*r/den:type===3?1/Math.max(1e-9,den)**2:1/den;
  return [x(hz),y(20*Math.log10(Math.max(1e-9,mag)))];
 });
 const line=points.map(([a,b],i)=>`${i?'L':'M'}${a.toFixed(2)} ${b.toFixed(2)}`).join(' ');
 const area=`${line} L${W-R} ${H-B} L${L} ${H-B} Z`;
 const labels=['LP 12 dB','BP 12 dB','HP 12 dB','Ladder 24 dB'];
 return <div style={{margin:'0 0 8px',border:'1px solid currentColor',borderColor:'color-mix(in srgb, currentColor 18%, transparent)',borderRadius:5,background:'rgba(0,0,0,.12)',padding:'5px 7px 0'}}>
  <div style={{display:'flex',justifyContent:'space-between',fontSize:10,opacity:.75,letterSpacing:'.06em'}}><span>{labels[type]??labels[0]}</span><span>{Math.round(cutoff)} Hz</span></div>
  <svg viewBox={`0 0 ${W} ${H}`} role="img" aria-label="Illustrative filter frequency response" style={{width:'100%',display:'block',maxHeight:155,color:'var(--sentia-accent, #ed00ee)'}}>
   <defs><linearGradient id={id} x1="0" x2="0" y1="0" y2="1"><stop offset="0%" stopColor="currentColor" stopOpacity=".32"/><stop offset="100%" stopColor="currentColor" stopOpacity=".015"/></linearGradient></defs>
   {[20,50,100,200,500,1000,2000,5000,10000,20000].map(hz=><g key={hz}><line x1={x(hz)} x2={x(hz)} y1={T} y2={H-B} stroke="#8997bd" strokeOpacity=".16"/>{[20,100,1000,10000,20000].includes(hz)&&<text x={x(hz)} y={H-8} fontSize="9" textAnchor={hz===20?'start':hz===20000?'end':'middle'} fill="#9aa6c4">{hz>=1000?`${hz/1000}k`:hz}</text>}</g>)}
   {[12,0,-12,-24,-36,-48].map(db=><g key={db}><line x1={L} x2={W-R} y1={y(db)} y2={y(db)} stroke="#8997bd" strokeOpacity={db===0?.35:.15}/><text x={L-5} y={y(db)+3} fontSize="9" textAnchor="end" fill="#9aa6c4">{db}</text></g>)}
   <path d={area} fill={`url(#${id})`}/><line x1={x(fc)} x2={x(fc)} y1={T} y2={H-B} stroke="currentColor" strokeOpacity=".4" strokeDasharray="3 4"/><path d={line} fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinejoin="round"/>
  </svg>
 </div>
}
