import {Menu,MenuList,MenuItem} from '@fluentui/react-components';
import {MenuPopover} from './MenuSurface.jsx';
import {recordSupport,request} from './desktopBridge.js';
import {mailSaveFailure,mailSaveResult} from './mailSave.mjs';
import {runMailBatch} from './batchMail.mjs';

export async function saveRows(session,items,format,notify) {
  let canceled=false;
  function cancel(){
    canceled=true;
    request('cancel_mail_save',{session}).catch(()=>{});
  }
  notify({key:'savingMail'});
  try {
    if(items.size===1) {
      const [nid,subject]=items.entries().next().value;
      const result=mailSaveResult(await request('save_mail',{session,nid,format}));
      if(result)recordSupport('mail');
      notify(result?{...result,subject}:null);return;
    }
    const result=await runMailBatch({request,session,format,total:items.size,canceled:()=>canceled,
      *entries(){for(const [nid,subject] of items)yield {nid,subject:subject||''};},
      progress:progress=>notify({key:'savingMail',progress,cancel})});
    notify(result);
    if(result)recordSupport('mail',result.args[0]);
  } catch(e) {notify(mailSaveFailure(e.message));}
}

export function RowSaveMenu({menu,close,save,pdf,t,file,ready}) {
  if(!menu)return null;
  const count=menu.items.size;
  return <Menu open positioning={{target:menu.point,position:'below',align:'start'}}
    onOpenChange={(_,data)=>{if(!data.open)close();}}>
    <MenuPopover><MenuList>{['eml','msg'].filter(f=>file['export_'+f]).map(format=>
      <MenuItem key={format} disabled={count===1 && !ready} onClick={()=>save(format)}>
        {count===1?t('singleMailAs',format.toUpperCase()):t('batchMailAs',count,format.toUpperCase())}
      </MenuItem>)}
      {count===1?<MenuItem onClick={()=>pdf('single')}>{t('singleMailAs','PDF')}</MenuItem>:<>
        <MenuItem onClick={()=>pdf('separate')}>{t('pdfSeparate',count)}</MenuItem>
        <MenuItem onClick={()=>pdf('merged')}>{t('pdfMerged',count)}</MenuItem>
      </>}
    </MenuList></MenuPopover>
  </Menu>;
}
