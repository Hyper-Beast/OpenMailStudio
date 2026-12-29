import {Checkbox,Radio} from '@fluentui/react-components';
import {BatchProgress} from './BatchStatus.jsx';
import {useEffect,useMemo,useRef,useState} from 'react';
import {Menu,MenuItem,MenuList} from '@fluentui/react-components';
import {FolderOpen24Regular,ArrowExport20Regular,Mail20Regular} from '@fluentui/react-icons';
import {MenuPopover} from './MenuSurface.jsx';
import {exportFolders,exportScope} from './folderExport.mjs';
import {recordSupport,request} from './desktopBridge.js';

export function FolderExport({target,close,folders,file,t,notify}) {
  const [options,setOptions]=useState(false),[recursive,recurse]=useState(false);
  const [format,choose]=useState(file.export_eml?'eml':'msg'),[progress,setProgress]=useState(null);
  const dialog=useRef(null),stop=useRef(false),busy=useRef(false);
  const tree=useMemo(()=>options?exportScope(folders,[target.nid],true):[],[options,folders,target.nid]);
  useEffect(()=>()=>{stop.current=true;},[]);
  useEffect(()=>{
    if(!options)return;
    const changed=()=>window.dispatchEvent(new Event('workspace-modal-change'));
    dialog.current.showModal();changed();return changed;
  },[options]);
  if(!options)return <Menu open persistOnItemClick positioning={{target:target.point,position:'below',align:'start'}}
    onOpenChange={(_,d)=>{if(!d.open)close();}}><MenuPopover><MenuList>
    <MenuItem onClick={()=>setOptions(true)}>{t('exportFolder')}</MenuItem></MenuList></MenuPopover></Menu>;
  const scope=recursive?tree:tree.slice(0,1);
  const own=tree[0]?.count??0,children=tree.slice(1).reduce((n,r)=>n+r.count,0);
  const total=own+(recursive?children:0),running=progress!==null;
  function cancel(){if(busy.current){stop.current=true;request('cancel_mail_save',{session:file.session}).catch(()=>{});}else close();}
  async function run(){
    if(busy.current||!total||!file['export_'+format])return;
    busy.current=true;stop.current=false;setProgress({saved:0,skipped:0,total,format});
    const result=await exportFolders(request,file.session,scope,format,()=>stop.current,setProgress);
    notify(result);close();
    if(result?.args)recordSupport('mail',result.args[0]);
  }
  return <dialog ref={dialog} className="folder-export" aria-labelledby="folder-export-title" onCancel={e=>{e.preventDefault();cancel();}}>
    <h2 id="folder-export-title">{t('exportFolder')}</h2>
    <div className="export-source"><FolderOpen24Regular aria-hidden="true"/>
      <div><strong><bdi>{tree[0]?.name||file.name}</bdi></strong>
        <div>{t('exportCount',total)}</div>
      </div>
    </div>
    {running?<BatchProgress progress={progress} t={t}/>:<>
    <label className="export-recursive">
      <Checkbox aria-label={t('includeSubfolders')} checked={recursive} disabled={running} onChange={e=>recurse(e.target.checked)}/>
      {t('includeSubfolders')}
      {children>0&&<small>{t('childMailCount',children)}</small>}
    </label>
    <fieldset disabled={running}><legend>{t('folderFormat')}</legend>
      <div className="export-formats">
        {['eml','msg'].filter(f=>file['export_'+f]).map(f=><label key={f}>
          <Radio name="mail-format" value={f} disabled={running} aria-label={f.toUpperCase()} checked={format===f} onChange={()=>choose(f)}/>
          <span><strong>{f.toUpperCase()}</strong><small>{t(f==='eml'?'folderEml':'folderMsg')}</small></span>
        </label>)}
      </div>
    </fieldset>
    </>}
    <footer>
      <button onClick={cancel}>{t('dialogCancel')}</button>
      <button disabled={running||!total||!file['export_'+format]} onClick={run}>
        {running?<Mail20Regular/>:<ArrowExport20Regular/>}{t('pickExportFolder')}
      </button>
    </footer>
  </dialog>;
}
