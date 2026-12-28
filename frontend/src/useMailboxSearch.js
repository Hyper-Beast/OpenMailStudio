import {useEffect,useRef,useState} from 'react';
import {flushSync} from 'react-dom';
import {request} from './desktopBridge.js';
import {defaultIncludeBody,parseQuery,highlightTerms} from './query.mjs';

export function useMailboxSearch(session,folder) {
  const [query,changeQuery]=useState(''),[scope,setScope]=useState('folder'),[include,setInclude]=useState(defaultIncludeBody);
  const [recent,setRecent]=useState([]),[scan,setScan]=useState(null);
  const [draft,setDraft]=useState({});
  const current=useRef(null);
  useEffect(()=>()=>{current.current=null;},[session]);
  function clear() {current.current=null;changeQuery('');setDraft({});setInclude(defaultIncludeBody);setScan(null);}
  function submit(value,criteria,options={}) {
    const activeScope=options.scope??scope,body=options.include??include;
    const text=value.trim();
    if (!folder || (text ? !parseQuery(value) : !Object.keys(criteria).length)) return false;
    const job={stop:false};current.current=job;
    changeQuery(text);if(text)setRecent(prev=>[text,...prev.filter(s=>s!==text)].slice(0,6));
    const initial={text,criteria,scope:activeScope,include:body,terms:highlightTerms(text,criteria,body),bodySearch:!!criteria.body || (!!text && body),status:'running',scanned:0,matches:0,incomplete:0};
    setScan(initial);
    async function run() {
      try {
        let {data}=await request('search',{session,nid:activeScope==='all'?0:folder,query:text,subfolders:activeScope==='subfolders',include_body:body,criteria});
        let publishedFirst=false;
        while (current.current===job) {
          const status=data.finished?'done':job.stop?'stopped':'running';
          const progress={...initial,...data,status};
          if (data.matches && !publishedFirst) {
            publishedFirst=true;
            // Enqueue the first visible page before the next (possibly expensive body) scan.
            flushSync(()=>setScan(progress));
            await Promise.resolve();
          } else setScan(progress);
          if (status!=='running') return;
          if (current.current!==job) return;
          if (job.stop) {setScan({...progress,status:'stopped'});return;}
          ({data}=await request('search_step',{session,token:data.token}));
        }
      } catch(e) {if (current.current===job) setScan(prev=>({...prev,status:'error',error:e.message}));}
    }
    run();return true;
  }
  return {query,changeQuery,scope,setScope,include,setInclude,recent,scan,submit,clear,draft,setDraft,
    stop:()=>{if(current.current) current.current.stop=true;}};
}
