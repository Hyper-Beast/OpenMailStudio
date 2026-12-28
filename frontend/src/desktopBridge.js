const wire = window.chrome?.webview;
const pending = new Map(), listeners = new Set(), previewListeners = new Set();
const conversionListeners=new Set();
const supportListeners=new Set();
const recentListeners=new Set();
const copyListeners=new Set();
let seq = 0;
wire?.addEventListener('message', ({data:m}) => {
  if (!m || !Number.isSafeInteger(m.id)) return;
  if(m.id===0 && m.status==='support'){for(const fn of supportListeners)fn(m.data.kind);return;}
  if(m.id===0 && m.status==='copy_menu'){for(const fn of copyListeners)fn(m.data);return;}
  if(m.id===0 && m.status==='recent'){for(const fn of recentListeners)fn(m.data);return;}
  if (m.id===0 && m.status==='conversion') {for(const fn of conversionListeners) fn(m.data);return;}
  if (m.id === 0 && m.status === 'body') {for (const fn of previewListeners) fn(m); return;}
  if (m.id === 0) { for (const fn of listeners) fn(m.status,m.data); return; }
  const waiter = pending.get(m.id);
  if (!waiter) return;
  if (m.status === 'progress') {waiter.onProgress?.(m.data);return;}
  pending.delete(m.id);
  if (m.status === 'ok' || m.status === 'dismissed') waiter.resolve(m);
  else waiter.reject(Object.assign(new Error(m.data?.code || m.status),{kind:m.data?.kind,offset:m.data?.offset,recoverable:m.data?.recoverable===true,sourceName:m.data?.source_name,
    space:m.data?.code==='recovery.low_space'?m.data:undefined}));
});
export function onSession(fn) {
  listeners.add(fn); return () => listeners.delete(fn);
}
export function onBody(fn) {previewListeners.add(fn); return () => previewListeners.delete(fn);}
export function onRecent(fn) {recentListeners.add(fn);return ()=>recentListeners.delete(fn);}
export function onCopyMenu(fn) {copyListeners.add(fn);return ()=>copyListeners.delete(fn);}
export function finishCopy(ticket,choice) {
  wire?.postMessage({id:++seq,op:'copy_choice',ticket,choice});
}
export function onConversion(fn) {conversionListeners.add(fn);return ()=>conversionListeners.delete(fn);}
export function onSupport(fn) {supportListeners.add(fn);return ()=>supportListeners.delete(fn);}
export function finishRepairPrompt() {
  wire?.postMessage({id:++seq,op:'support_repair_result'});
}
// Fire and forget. A reminder must never occupy a worker request slot or fail a save.
export function recordSupport(event,count=1) {
  if(!Number.isSafeInteger(count)||count<1)return;
  try {wire?.postMessage({id:++seq,op:'support_count',event,count:Math.min(11,count)});}
  catch { /* The window may already be closing. */ }
}
export function bodyLayout(op,fields) {
  wire?.postMessage({id:++seq,op,...fields});
}
export function clearSelection(session) {
  wire?.postMessage({id:++seq,op:'clear_selection',session});
}
export function publishLanguage(lang) {
  wire?.postMessage({id:++seq,op:'ui_language',lang});
}
export async function request(op, fields={}, onProgress) {
  return new Promise((resolve,reject) => {
    if (!wire || (pending.size >= 6 && op !== 'close' && op !== 'open_rebuilt' && op !== 'cancel_pst_check')) { reject(new Error(wire ? 'busy' : 'worker_failed')); return; }
    const id = ++seq;
    const message={id,op,...fields};
    if(JSON.stringify(message).length>24576){reject(new Error('request_limit'));return;}
    pending.set(id,{resolve,reject,onProgress});
    try { wire.postMessage(message); } catch (err) {pending.delete(id);reject(err);}
  });
}
