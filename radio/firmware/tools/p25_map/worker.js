/* This worker has no network operations. Objects are discarded on reset. */
"use strict";
let codec;
function copy(index,T) {
  const pos=codec.ptr(index),n=codec.size(index);
  return new T(codec.memory.buffer,pos,n).slice();
}
self.onmessage=async e=>{
  const q=e.data;
  try {
    if(q.op==='start'){
      const wasm=Uint8Array.from(atob(q.wasm),v=>v.charCodeAt(0));
      codec=(await WebAssembly.instantiate(wasm,{})).instance.exports;
      if(!q.bytes.byteLength||q.bytes.byteLength>64*1024*1024)throw 7;
      const pos=codec.reserve(q.bytes.byteLength);
      if(!pos)throw 7;
      new Uint8Array(codec.memory.buffer,pos,q.bytes.byteLength).set(new Uint8Array(q.bytes));
      self.postMessage({op:'stage',kind:q.kind});
      const code=codec.convert(q.kind,q.lat,q.lon,q.radius,q.tiled?1:0);
      if(code)throw code;
      const bytes=copy(0,Uint8Array);
      self.postMessage({op:'done',stats:copy(1,Int32Array),bytes},[bytes.buffer]);
    }else if(q.op==='render'){
      const code=codec.draw(Math.round(q.lat*1e6),Math.round(q.lon*1e6),q.mpp);
      if(code)throw code;
      const lines=copy(2,Int16Array),labels=copy(3,Uint8Array),stats=copy(1,Int32Array);
      self.postMessage({op:'view',id:q.id,lines,labels,stats},[lines.buffer,labels.buffer]);
    }
  } catch(err){self.postMessage({op:'error',code:Number.isInteger(err)?err:8})}
};
