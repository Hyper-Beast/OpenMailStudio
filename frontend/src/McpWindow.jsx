import {useEffect,useLayoutEffect,useRef,useState} from 'react';
import {ArrowLeft20Regular,PlugConnected24Regular,History20Regular,Delete16Regular,ArrowDownload16Regular,Copy16Regular,Checkmark16Regular,ChevronRight16Regular,BookOpen20Regular,Info20Regular,Lightbulb20Regular} from '@fluentui/react-icons';
import {request} from './desktopBridge.js';
import './mcp.css';
import {connection,guideText,locales} from './mcpLocales.mjs';
import {guideExamples} from './mcpExamples.mjs';
import {activityText,activityFields} from './mcpActivity.mjs';
const names={codex:'Codex',claude:'Claude Desktop',deepseek:'DeepSeek Harness',local:'Local'};
const logLabels={
 en:'Clear|Export CSV|Open folder|Session ended|Succeeded|Failed|Partial|Cancelled|Cancelling|Interrupted|Saved|Duplicates|Connect|Disconnect|Previous|Next|Sessions',
 zh:'清空|导出日志|打开输出目录|会话已结束|成功|失败|部分完成|已取消|正在取消|意外中断|已保存|重复|建立连接|断开连接|上一页|下一页|会话'
};
const operations='find_mailboxes get_mailbox_info list_folders search_messages get_message search_attachments export_messages export_attachments find_duplicate_attachments export_manifest convert_ost_to_pst split_pst merge_pst check_pst repair_pst'.split(' ');
const actions={zh:'查找邮箱 获取邮箱信息 列出目录 搜索邮件 读取邮件 搜索附件 导出邮件 批量提取 附件查重 导出清单 转换邮箱 拆分PST 合并PST 检查PST 修复PST'.split(' ')};
const labels={
 en:'MCP service|Find, read and export local mail with your AI assistant.|Clients|Not detected|Not configured|Awaiting confirmation|Conflict · check existing entry|Invalid configuration|Check file permissions|Launcher unavailable|Client policy|Set up|Remove|Detect again|Cancel|Continue|Offline|Connected|Activity|Copy|In Connectors add openmailstudio as a local stdio server. Paste the command, then copy and paste arguments on separate lines. Confirm and test.|Access revoked. Remove openmailstudio from Connectors in DeepSeek Harness.|Try again|Revoke|Revoking stops unfinished work at the next safe point.|Copy command|Running|Queued',
 zh:'MCP 服务|让 AI 助手在本机查找、读取和导出邮件。|客户端配置|未检测到|未配置|待确认|配置冲突，请检查同名条目|配置文件格式错误|请检查配置文件写入权限|启动程序不可用|客户端策略限制|一键配置|移除配置|重新检测|取消|继续配置|未连接|已连接|操作日志|复制|在连接器中添加本地 stdio 服务 openmailstudio，粘贴已复制的命令，再点“复制参数”并逐行粘贴到参数栏。确认后测试。|已撤销授权。请在 DeepSeek Harness 的连接器中移除 openmailstudio。|重试|撤销|撤销后未完成的任务将在当前文件安全处理后停止。|复制命令|执行中|排队'
};
export function mcpText(lang='en'){
 if(!lang)lang='en';
 const keys='title intro clients missing ready guide conflict invalid_config access_denied launcher policy add remove detect cancel continue offline connected log copy instructions removeConnector retry revoke warning command running queued'.split(' ');
 const language=lang.split('-')[0],other=locales[lang]||locales[language];
 const words=(other?.[0]||labels[language]||labels.en).split('|');
 const log=other?other[1].split('|'):[...(logLabels[language]||logLabels.en).split('|'),language==='zh'?'复制参数':'Copy arguments'];
 const captions='clear export openDirectory ended succeeded failed partial cancelled cancelling interrupted saved duplicates connect disconnect previous nextPage sessions args'.split(' ');
 return Object.fromEntries([...keys.map((k,i)=>[k,words[i]]),...captions.map((k,i)=>[k,log[i]]),
   ...operations.map((k,i)=>[k,(other?.[2].split('|')||actions[language])?.[i]||k.replaceAll('_',' ')])]);
}
const invoke=(action,fields={})=>request('mcp',{action,...fields}).then(r=>r.data);
function ConfirmAccess({lang,t,pending,ask,act}){
 const dialog=useRef(null);
 const {client,action}=pending,switching=action==='switch',adding=action==='add'||switching;
 const text=connection(lang,client);
 useLayoutEffect(()=>{
   const el=dialog.current;
   el.showModal();
   el.querySelector('button').focus();
   return ()=>el.close();
 },[]);
 return <dialog className="mcp-confirm" ref={dialog} role="alertdialog" aria-labelledby="mcp-question"
   aria-describedby="mcp-explanation" onCancel={()=>ask(null)}>
   <h2 id="mcp-question">{adding?text.title:names[client]}</h2>
   <div id="mcp-explanation">{switching&&<p>{text.switchWarning}</p>}{adding?<><p>{text.local}</p><p>{text.access}</p>
     <p className="mcp-sharing">{text.sharing}</p></>:<p>{t.warning}</p>}</div>
   <div className="mcp-actions">
     <button onClick={()=>ask(null)}>{t.cancel}</button>
     <button className="primary" onClick={()=>act(client,action)}>{switching?text.switchBuild:adding?t.continue:t.revoke}</button>
   </div>
 </dialog>;
}
function Example({parts,t,guide}){
 const [feedback,setFeedback]=useState('');
 const copied=feedback===guide.copied;
 useEffect(()=>{
   if(!feedback)return;
   const timer=setTimeout(()=>setFeedback(''),1500);
   return ()=>clearTimeout(timer);
 },[feedback]);
 async function copyExample(){
   try{await navigator.clipboard.writeText(parts.join(''));setFeedback(guide.copied);}
   catch{setFeedback(t.retry);}
 }
 return <div className="mcp-example">
   <span>{parts.map((part,i)=>i%2?<mark key={i}>{part}</mark>:part)}</span>
   <button type="button" onClick={copyExample} data-copied={copied}>
     {copied?<Checkmark16Regular/>:<Copy16Regular/>}
     <span aria-live="polite">{feedback||t.copy}</span>
   </button>
 </div>;
}
function GuideExamples({lang,t,guide}){
 const [active,select]=useState(0);
 const {title,hint,shortName,followUp,groups,intro,first}=guideExamples(lang);
 const {prompts,followUpAt}=groups[active];
 const rows=prompts.map(parts=><Example key={parts.join('')} {...{parts,t,guide}}/>);
 return <li className="mcp-examples">
   <h3>{title}</h3>
   <p>{intro}</p>
   <div className="mcp-topics" role="group" aria-label={title}>
     {groups.map(({label},i)=><button type="button" key={label} aria-pressed={active===i}
       onClick={()=>select(i)}>{label}</button>)}
   </div>
   {followUpAt===null?rows:<>
     {followUpAt>0&&<div className="mcp-first"><h4>{first}</h4>{rows.slice(0,followUpAt)}</div>}
     <h4 className="mcp-followup">{followUp}</h4>
     <div className="mcp-thread">{rows.slice(followUpAt)}</div>
   </>}
   <div className="mcp-example-hints"><Lightbulb20Regular aria-hidden="true"/>
     <div>{shortName}<br/>{hint}</div>
   </div>
 </li>;
}
function UsageGuide({lang,t,guide,onBack}){
 const heading=useRef(null);
 useLayoutEffect(()=>{heading.current.focus();},[]);
 return <section className="mcp-guide" aria-labelledby="mcp-guide-title">
     <div className="mcp-tools">
       <h2 ref={heading} tabIndex={-1} id="mcp-guide-title"><BookOpen20Regular/>{guide.title}</h2>
       <button className="mcp-log-link" type="button" onClick={onBack}><ArrowLeft20Regular/>{guide.back}</button>
     </div>
     <div className="mcp-guide-content">
      <div className="mcp-guide-page">
      <div className="mcp-guide-tip" role="note" aria-labelledby="mcp-tip-title">
        <Info20Regular aria-hidden="true"/>
        <div><strong id="mcp-tip-title">{guide.tipTitle}</strong><p>{guide.tipText}</p></div>
      </div>
      <ol>
       <li className="mcp-setup">
         <h3>{guide.choose}</h3>
         <div className="mcp-method">{connection(lang,'codex').app} / Claude Desktop<small>{t.add}</small></div>
         <p>{guide.setup}</p>
         <details>
           <summary className="mcp-method">DeepSeek Harness<small>{guide.manual}</small><ChevronRight16Regular/></summary>
           <p>{t.continue} → {t.instructions}</p>
         </details>
       </li>
       <GuideExamples {...{lang,t,guide}}/>
      </ol>
      <div className="mcp-guide-history"><History20Regular aria-hidden="true"/>{guide.check}</div>
      </div>
     </div>
 </section>;
}
export function McpWindow({lang}){
 const [data,set]=useState({}),[pending,ask]=useState(null),[note,tell]=useState(''),[busy,lock]=useState(false);
 const [restartClient,restart]=useState(null);
 const [showGuide,setGuide]=useState(false);
 const guideLink=useRef(null);
 function backToLog(){
   setGuide(false);
   guideLink.current.focus();
 }
 const t=mcpText(lang),guide=guideText(lang),log=activityText(lang);
 const [activity,update]=useState({rows:[],online:{}}),[offset,page]=useState(0),[expanded,expand]=useState(null);
 const rows=activity.rows, online=activity.online;
 useEffect(()=>{if(restartClient&&online[restartClient])restart(null);},[restartClient,online]);
 async function refresh(){
   try{const d=await invoke('inspect');if(d.error)tell(d.error);else set(d);}
   catch{tell('retry');}
 }
 useEffect(()=>{refresh();},[]);
 useEffect(()=>{
   let closed=false,timer;
   async function poll(){
     try{
       const d=await invoke('history',{offset});
       if(!closed&&d.rows){
         update(d);
         expand(prev=>{
           const row=prev&&d.rows.find(r=>r.jobId===prev.key);
           return row?(row.live?prev:{key:prev.key,data:{}}):null;
         });
       }else if(d.error)tell(d.error);
     }catch{tell('retry');}
     if(!closed)timer=setTimeout(poll,550);
   }
   poll();return ()=>{closed=true;clearTimeout(timer);};
 },[offset]);
 async function control(action,jobId){
   const reply=await invoke(action,{jobId});
   if(reply.error){tell(reply.error);return;}
   if(action==='details')expand({key:jobId,data:reply});
   if(action==='clear'){page(0);expand(null);}
 }
 const copy=text=>navigator.clipboard.writeText(text).catch(()=>tell('retry'));
 const count=state=>rows.filter(row=>row.status===state).length;
 async function act(client,action){
   ask(null);lock(true);tell('');restart(null);
   try{
     const d=await invoke(action,{client});
     if(d.error)tell(d.error);
     else if(client==='deepseek')tell(action==='remove'?'removeConnector':'instructions');
     else if(action==='add'||action==='switch')restart(client);
     await refresh();
   }catch{tell('retry');}finally{lock(false);}
 }
 return <main className="mcp" lang={lang} onKeyDown={event=>{
   if(showGuide&&!pending&&event.key==='Escape'){event.stopPropagation();backToLog();}
 }}>
  <div className="mcp-body">
  <aside className="mcp-clients">
  <header className="mcp-intro">
    <h1><PlugConnected24Regular/>{t.title}</h1>
    <p>{t.intro}</p>
  </header>
  <h2>{t.clients}</h2>
  {data.clients?.map(({client,state})=>{
    const owned=state==='restart'||state==='guide',guided=client==='deepseek',connected=online[client];
    const text=connection(lang,client);
    const switching=state==='other_build';
    const stateLabel=switching?text.otherBuild:state==='restart'?text.configured:t[state]||t.retry;
    const action=owned?'remove':switching?'switch':state==='ready'?'add':null;
    const button=switching?text.switchBuild:owned?(guided?t.revoke:t.remove):
      state==='missing'?t.detect:state==='ready'?(guided?t.continue:t.add):t.retry;
    return <div className="mcp-client" key={client} data-client={client}>
      <div><strong>{text.app}</strong>
      <span data-live={!!connected}>{connected&&owned?'':stateLabel+' · '}{connected?t.connected:t.offline}{connected>1?' · '+t.sessions+' '+connected:''}</span></div>
      <div className="mcp-actions">
      {state==='guide'&&<><button disabled={busy} onClick={()=>act(client,'add')}>{t.command}</button>
        <button disabled={busy} onClick={()=>act(client,'copyArgs')}>{t.args}</button></>}
      <button disabled={busy} className={!owned&&state==='ready'?'primary':''}
        onClick={()=>action?ask({client,action}):refresh()}>{button}</button>
      </div>
      {restartClient===client&&!connected&&<p role="status">{text.next} {guide.direct}</p>}
    </div>;
  })}
  {note&&<p role="status">{t[note]||t.retry}{note==='instructions'&&<> {guide.direct}</>}</p>}
  <button ref={guideLink} type="button" className="mcp-guide-link" aria-pressed={showGuide}
    onClick={()=>setGuide(!showGuide)}>
    <BookOpen20Regular/>{guide.title}<ChevronRight16Regular/>
  </button>
  </aside>
  {pending&&<ConfirmAccess {...{lang,t,pending,ask,act}}/>}
  {showGuide&&<UsageGuide {...{lang,t,guide}} onBack={backToLog}/>}
  <section className="mcp-log" hidden={showGuide}>
  <div className="mcp-tools"><h2><History20Regular/>{t.log}</h2>
    <button disabled={!activity.history} onClick={()=>control('clear')}><Delete16Regular/>{t.clear}</button>
    <button disabled={!activity.history} onClick={()=>control('export')}><ArrowDownload16Regular/>{t.export}</button></div>
  {!rows.length?<div className="mcp-empty"><History20Regular/>{guide.empty}</div>:
    <div className="mcp-rows">{rows.map(r=>{
      const connectionEvent=r.op==='connect'||r.op==='disconnect';
      const search=r.op==='search_messages'||r.op==='search_attachments'||r.op==='find_mailboxes';
      const status=r.status==='disconnected'?log.normal:
        r.op==='disconnect'&&r.status==='interrupted'?log.lost:t[r.status];
      const at=new Date(r.time).toLocaleTimeString(lang||undefined,{hour12:false});
      const session=t.sessions+' '+r.session.slice(0,8);
      const progress=search&&['succeeded','partial'].includes(r.status)?log.matches+' '+r.processed:
        r.total?r.processed+' / '+r.total:r.processed||'';
      const summary=[at,names[r.client],session,t[r.op],status,progress,r.error].filter(Boolean).join(' · ');
      const show=expanded?.key===r.jobId;
      const detail=r.live?{...(show&&expanded.data),...r.detail}:{};
      const fields=activityFields(detail,log);
      const preview=fields.filter(([key])=>key!==log.directory&&key!==log.output)
        .map(([key,value])=>key+' '+value).join(' · ');
      const counts=search||connectionEvent||r.op==='get_message'?'':[
        t.saved+' '+r.saved,t.duplicates+' '+r.duplicates,t.failed+' '+r.failed].join(' · ');
      return <div className="mcp-row" key={r.jobId}>
        <button className="mcp-summary" aria-expanded={show} onClick={()=>show?expand(null):r.live&&!connectionEvent?control('details',r.jobId):expand({key:r.jobId,data:{}})}>
          <ChevronRight16Regular/><time>{at}</time>
          <span>{names[r.client]}<small>{session}</small></span>
          <span className="mcp-operation"><strong>{t[r.op]}</strong>
            {preview&&<small data-hint={preview}>{preview}</small>}</span>
          <span>{progress}</span><b data-state={r.status}>{status}</b></button>
        {!r.end&&<button disabled={r.status==='cancelling'} onClick={()=>control('cancel',r.jobId)}>{t.cancel}</button>}
        {show&&<div className="mcp-detail">
          <div>{[session,status,!connectionEvent&&(r.duration/1000).toFixed(1)+' s',progress,counts,r.error].filter(Boolean).join(' · ')}</div>
          {!r.live&&!connectionEvent&&<p>{log.hidden}</p>}
          {fields.length>0&&<dl>{fields.map(([label,value])=><div key={label}>
            <dt>{label}</dt><dd dir="auto">{value}</dd>
          </div>)}</dl>}
          {(detail.directory||detail.output)&&<button onClick={()=>control('openDirectory',r.jobId)}>{t.openDirectory}</button>}
          <button onClick={()=>copy(summary)}>{t.copy}</button></div>}
      </div>;
    })}</div>}
  <div className="mcp-status">{t.connected} {Object.keys(online).length} · {t.running} {count('running')+count('cancelling')} · {t.queued} {count('queued')}
    {activity.history>50&&<> <button disabled={!offset} onClick={()=>page(offset-50)}>{t.previous}</button> <button disabled={offset+50>=activity.history} onClick={()=>page(offset+50)}>{t.nextPage}</button></>}
  </div>
  </section></div>
 </main>;
}
