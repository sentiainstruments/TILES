import {useEffect,useRef,useState} from 'react'
import type {RefObject} from 'react'
import {createDisplay,createKnob,loadEngine,pictureFromRecord} from '../../../shared/look/index.js'
import type {Display,Knob,TilesEngine} from '../../../shared/look/index.js'
import {pictureRecord} from './preset'
import engineUrl from '../../../shared/look/tiles_engine.wasm?url'

let enginePromise:Promise<TilesEngine>|undefined
function getEngine(){return enginePromise??(enginePromise=loadEngine(engineUrl).catch(error=>{enginePromise=undefined;throw error}))}

export function SentiaSoundDisplay({record,active,analyser,displayRef}:{record:Uint8Array;active:boolean;analyser:AnalyserNode|null;displayRef:RefObject<Display|null>}){
 const canvas=useRef<HTMLCanvasElement>(null)
 const [error,setError]=useState('')
 useEffect(()=>{
  if(!canvas.current)return
  const d=createDisplay(canvas.current)
  displayRef.current=d
  return ()=>{d.stop();d.releaseAll();if(displayRef.current===d)displayRef.current=null}
 },[displayRef])
 useEffect(()=>{
  const d=displayRef.current;if(!d)return
  if(active)d.start();else{d.stop();d.releaseAll()}
  return ()=>d.stop()
 },[active,displayRef])
 useEffect(()=>{
  let cancelled=false
  if(active)void getEngine().then(lib=>{
   if(cancelled)return
   const d=displayRef.current
   d?.setPicture(pictureFromRecord(lib,pictureRecord(record)));d?.drawOnce();setError('')
  }).catch(e=>{if(!cancelled)setError(`Sound display unavailable: ${String(e)}`)})
  return ()=>{cancelled=true}
 },[record,active,displayRef])
 useEffect(()=>{displayRef.current?.setAnalyser(analyser)},[analyser,displayRef])
 return <div className="tl-screen sw-sound-display"><canvas ref={canvas} role="img" aria-label="Animated sound picture"/>{error&&<p role="status" className="sw-display-error">{error}</p>}</div>
}

type DialProps={label:string;value:number;min:number;max:number;step:number;onChange:(v:number)=>void;unit?:string;preview?:boolean}
export function SentiaDial({label,value,min,max,step,onChange,unit='',preview=true}:DialProps){
 const host=useRef<HTMLDivElement>(null),knob=useRef<Knob|null>(null)
 const latest=useRef({value,onChange});latest.current={value,onChange}
 // Frequency knobs use equal travel per octave; other dials stay linear.
 const logarithmic=label.toLowerCase()==='cutoff' && min>0 && max>min
 const fraction=(v:number)=>Math.max(0,Math.min(1,logarithmic?Math.log(Math.max(min,v)/min)/Math.log(max/min):(v-min)/(max-min)))
 const fromFraction=(v:number)=>logarithmic?min*Math.pow(max/min,Math.max(0,Math.min(1,v))):min+v*(max-min)
 const digits=Math.max(0,Math.ceil(-Math.log10(step)))
 const snap=(v:number)=>Number(Math.max(min,Math.min(max,min+Math.round((v-min)/step)*step)).toFixed(digits))
 useEffect(()=>{
  const node=host.current;if(!node)return
  const norm=fraction
  const quantize=(v:number)=>Number(Math.max(min,Math.min(max,min+Math.round((v-min)/step)*step)).toFixed(digits))
  const format=(v:number)=>`${quantize(fromFraction(v))}${unit}`
  const k=createKnob(node,{label:label,value:norm(latest.current.value),format,onInput:v=>{const real=quantize(fromFraction(v));latest.current.onChange(real)}})
  knob.current=k
  const updateTitle=()=>{const valueText=k.el.getAttribute('aria-valuetext')??'';k.el.title=`${label}: ${valueText}${preview?'':' (device preset parameter; local preview may differ)'}`}
  updateTitle()
  const valueObserver=new MutationObserver(updateTitle)
  valueObserver.observe(k.el,{attributes:true,attributeFilter:['aria-valuetext']})
  // Use real parameter increments for keyboard arrows instead of 2% of a range.
  const key=(e:KeyboardEvent)=>{const delta=['ArrowUp','ArrowRight'].includes(e.key)?1:['ArrowDown','ArrowLeft'].includes(e.key)?-1:0;if(!delta)return;e.preventDefault();e.stopImmediatePropagation();const n=quantize(latest.current.value+delta*step*(e.shiftKey?10:1));k.set(norm(n));latest.current.onChange(n)}
  k.el.addEventListener('keydown',key,true)
  return ()=>{valueObserver.disconnect();k.el.removeEventListener('keydown',key,true);k.destroy();knob.current=null}
 },[label,min,max,step,unit,preview,digits,logarithmic])
 useEffect(()=>{const k=knob.current;if(k&&Math.abs(k.get()-fraction(snap(value)))>1e-7)k.set(fraction(snap(value)))},[value,min,max,step,digits,logarithmic])
 return <div className="sw-dial sw-shared-dial" ref={host}/>
}
