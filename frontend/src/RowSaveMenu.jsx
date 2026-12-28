import {Menu,MenuList,MenuItem} from '@fluentui/react-components';
import {MenuPopover} from './MenuSurface.jsx';
import {recordSupport,request} from './desktopBridge.js';
import {isItemExportFailure,mailSaveFailure,mailSaveResult} from './mailSave.mjs';

export async function saveRows(session,items,format,notify) {
  let batch,saved=0,skipped=0,notes=new Set(),code;
  notify({key:'savingMail'});
  try {
    if(items.size===1) {
      const [nid,subject]=items.entries().next().value;
      const result=mailSaveResult(await request('save_mail',{session,nid,format}));
      if(result)recordSupport('mail');
      notify(result?{...result,subject}:null);return;
    }
    const grant=await request('batch_begin',{session,count:items.size,format});
    if(grant.status==='dismissed'){notify(null);return;}
    batch=grant.id;
    for(const [nid,subject] of items) {
      try {
        // The list header is already bounded. The native filename helper shortens it
        // after sanitizing and keeps surrogate pairs intact.
        if(/[\uD800-\uDFFF]/u.test(subject)) throw Error('export.subject_encoding');
        const r=await request('batch_entry',{session,batch,nid,subject});
        ++saved;
        for(const note of mailSaveResult(r)?.notices??[]) notes.add(note);
      } catch(e) {
        if(!/exists/.test(e.message) && !isItemExportFailure(e,format)) {
          code=e.message;
          break;
        }
        ++skipped;
        code??=e.message;
      }
    }
    notify({key:'batchMailResult',args:[saved,items.size],code,skipped,notices:[...notes],
      level:code?'alert':notes.size?'warning':'status'});
  } catch(e) {notify(mailSaveFailure(e.message));}
  finally {
    if(batch)await request('batch_end',{session,batch}).catch(()=>{});
    recordSupport('mail',saved);
  }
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
