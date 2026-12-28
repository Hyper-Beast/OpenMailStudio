import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {fileURLToPath} from 'node:url';
import {translate} from '../src/locale.mjs';
import {readFile} from 'node:fs/promises';

test('batch export preserves a Unicode subject through both entries and releases the batch',async({page})=>{
  await page.evaluate(()=>{
    window.sent=[];window.counts=[];
    window.chrome={webview:{addEventListener:(_,fn)=>{window.reply=fn;},postMessage:m=>{
      if(m.op==='support_count'){window.counts.push([m.event,m.count]);return;}
      window.sent.push(m);
      if(m.op==='batch_entry' && (m.nid===12 || (m.nid===13 && window.stopCode))){
        const kind=m.nid===12?window.failureKind:'io';
        const code=m.nid===13?window.stopCode:kind==='io'?'candidate.storage':'candidate.class';
        queueMicrotask(()=>window.reply({data:{id:m.id,status:'error',data:{kind,code}}}));
        return;
      }
      const valid=m.op!=='batch_entry'||m.subject.isWellFormed();
      queueMicrotask(()=>window.reply({data:{id:m.id,status:valid?'ok':'error',data:{}}}));
    }}};
  });
  const bundle=await build({stdin:{contents:"import {saveRows} from './src/RowSaveMenu.jsx';window.saveRows=saveRows;",
    resolveDir:fileURLToPath(new URL('../',import.meta.url))},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  const subject='A'.repeat(219)+'📨 follow-up';
  for(const format of ['eml','msg']) {
    const result=await page.evaluate(async({subject,format})=>{
      window.sent=[];let last;
      await window.saveRows(1,new Map([[10,subject],[11,'Next']]),format,n=>{last=n;});
      return {ops:window.sent.map(m=>m.op),subject:window.sent[1].subject,saved:last.args};
    },{subject,format});
    expect(result).toEqual({ops:['batch_begin','batch_entry','batch_entry','batch_end'],subject,saved:[2,2]});
  }
  const failed=await page.evaluate(async()=>{
    window.sent=[];let last;
    await window.saveRows(1,new Map([[10,'Next'],[11,'\uD800']]),'eml',n=>{last=n;});
    return {ops:window.sent.map(m=>m.op),code:last.code,saved:last.args};
  });
  expect(failed).toEqual({ops:['batch_begin','batch_entry','batch_end'],code:'export.subject_encoding',saved:[1,2]});
  for(const kind of ['unsupported','io']){
    const result=await page.evaluate(async kind=>{
      window.failureKind=kind;window.sent=[];let last;
      await window.saveRows(1,new Map([[11,'First'],[12,'Rejected'],[13,'Last']]),'msg',n=>{last=n;});
      return {attempted:window.sent.filter(m=>m.op==='batch_entry').map(m=>m.nid),
        end:window.sent.at(-1).op,saved:last.args,skipped:last.skipped};
    },kind);
    expect(result).toMatchObject(kind==='io'?{attempted:[11,12],end:'batch_end',saved:[1,3]}:
      {attempted:[11,12,13],end:'batch_end',saved:[2,3],skipped:1});
  }
  for(const stopCode of ['output.disk_full','export.destination_changed','browse.source_changed','browse.canceled']){
    const result=await page.evaluate(async stopCode=>{
      window.failureKind='unsupported';window.stopCode=stopCode;window.sent=[];let last;
      await window.saveRows(1,new Map([[11,'First'],[12,'Skipped'],[13,'Stopped'],[14,'Next']]),'msg',n=>{last=n;});
      return {attempted:window.sent.filter(m=>m.op==='batch_entry').map(m=>m.nid),
        end:window.sent.at(-1).op,saved:last.args,skipped:last.skipped,code:last.code};
    },stopCode);
    expect(result).toEqual({attempted:[11,12,13],end:'batch_end',saved:[1,4],skipped:1,code:stopCode});
  }
  expect(await page.evaluate(()=>window.counts)).toEqual([2,2,1,2,1,1,1,1,1].map(n=>['mail',n]));
});

test('Escape dismisses the PDF notice before closing a detached reader',async({page})=>{
  const t=translate('en');
  await page.route('https://mail.invalid/reader.html',route=>route.fulfill({contentType:'text/html',body:'<div id="root"></div>'}));
  await page.goto('https://mail.invalid/reader.html');
  await page.evaluate(()=>{
    let emit;
    window.closeRequests=0;
    window.chrome.webview={addEventListener:(_,fn)=>emit=fn,postMessage:m=>{
      let data={};
      if(m.op==='reader_info')data={nid:1,lang:'en',source_kind:'eml'};
      if(m.op==='reader_close')window.closeRequests++;
      if(m.op==='item'||m.op==='pdf_item')data={nid:1,subject:'Test',state:'ok',body:'Text',body_state:'plain',
        sender:'',recipients:'',cc:'',attachments_state:'ok',attachments:[{nid:2,name:'test.txt',by_value:true,pdf_name:'test.txt',pdf_index:1}]};
      if(m.op==='pdf_recipients')data={nid:1,offset:0,total:0,rows:[]};
      if(m.op==='pdf_write')data={showAttachmentNotice:true};
      queueMicrotask(()=>emit({data:{id:m.id,session:1,status:'ok',data}}));
    }};
  });
  const bundle=await build({entryPoints:['src/Desktop.jsx'],absWorkingDir:fileURLToPath(new URL('../',import.meta.url)),
    bundle:true,write:false,jsx:'automatic',format:'iife',define:{__OPENMAILSTUDIO_VERSION__:'"test"'},loader:{'.css':'empty','.png':'dataurl'}});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  await page.getByRole('button',{name:t('saveMail'),exact:true}).click();
  await page.getByRole('menuitem',{name:t('singleMailAs','PDF')}).click();
  const dialog=page.getByRole('dialog',{name:t('pdfNoticeTitle')});
  await expect(dialog).toBeVisible();
  await page.keyboard.press('Escape');
  await expect(dialog).toBeHidden();
  expect(await page.evaluate(()=>window.closeRequests)).toBe(0);
  await page.keyboard.press('Escape');
  expect(await page.evaluate(()=>window.closeRequests)).toBe(1);
});

test('long file notifications wrap within narrow viewports and enlarged text',async({page})=>{
  const bundle=await build({stdin:{contents:`import React from 'react';import {createRoot} from 'react-dom/client';
    import {FluentProvider,webLightTheme} from '@fluentui/react-components';
    import {FileNotifications} from './src/FileNotifications.jsx';import {translate} from './src/locale.mjs';
    createRoot(document.getElementById('root')).render(<FluentProvider theme={webLightTheme}><FileNotifications
      value={{key:'mailSavedWithNotes',level:'warning',subject:'Synthetic long subject '.repeat(20),notices:['mailAddressNonSmtp','mailRtfBody']}}
      t={translate('zh-Hans')}/></FluentProvider>);`,resolveDir:fileURLToPath(new URL('../',import.meta.url)),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.setContent('<div id="root"></div>');
  await page.addStyleTag({content:await readFile(new URL('../src/desktop.css',import.meta.url),'utf8')});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  for(const width of [1100,420,320]) {
    await page.setViewportSize({width,height:800});
    await page.addStyleTag({content:'.file-toast {font-size:24px;line-height:1.5}'});
    await expect(page.locator('.file-toast')).toBeVisible();
    await expect.poll(()=>page.locator('.file-toast').evaluate(el=>el.scrollWidth<=el.clientWidth+1)).toBe(true);
    const bounds=await page.locator('.file-toast').boundingBox();
    expect(bounds.x).toBeGreaterThanOrEqual(0);expect(bounds.x+bounds.width).toBeLessThanOrEqual(width);
    expect(await page.locator('.file-toast-subject').evaluate(el=>getComputedStyle(el).whiteSpace)).toBe('normal');
  }
});

test('mail and attachment saves share dismissible toasts, with persistent failure details',async({page})=>{
  const t=translate('zh-Hans');
  await page.setContent('<style>.desktop-list{height:250px;overflow:auto}.row-space{position:relative}.message-row{position:absolute}</style><div id="root"></div>');
  await page.evaluate(()=>{
    Object.defineProperty(navigator,'languages',{value:['zh-CN'],configurable:true});
    window.listeners=[];window.exportReply={status:'error',data:{code:'eml_export.charset'}};
    window.attachmentReply={status:'ok',data:{}};window.counts=[];
    window.chrome={webview:{addEventListener:(_,fn)=>window.listeners.push(fn),postMessage:m=>{
      if(m.op==='support_count'){window.counts.push([m.event,m.count]);return;}
      let data={},status='ok';
      const item={nid:42,subject:'Synthetic title',sender:'Synthetic sender',body:'Synthetic body',body_state:'plain',
        state:'ok',attachments_state:'ok',attachments:[{nid:7,name:'Synthetic.txt',by_value:true,state:'ok',method:1}],recipients:'',cc:''};
      if(m.op==='pick') data={name:'Synthetic.ost',folders:1,export_eml:true};
      else if(m.op==='folders') data={total:1,folders:[{nid:10,parent:0,name:'Synthetic folder',normal:1,mail_visible:true,inbox:true}]};
      else if(m.op==='page') data={total:1,offset:0,items:[item]};
      else if(m.op==='item') data={...item,sender_address:'actual@example.invalid'};
      else if(m.op==='save_mail') ({status,data}=window.exportReply);
      else if(m.op==='save_attachment') ({status,data}=window.attachmentReply);
      else return;
      queueMicrotask(()=>window.listeners.forEach(fn=>fn({data:{id:m.id,session:1,status,data}})));
    }}};
  });
  const bundle=await build({stdin:{contents:`import './src/Desktop.jsx';`,resolveDir:fileURLToPath(new URL('../',import.meta.url))},
    bundle:true,write:false,jsx:'automatic',format:'iife',define:{__OPENMAILSTUDIO_VERSION__:'"test"'},loader:{'.css':'empty','.png':'dataurl'}});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  await page.getByRole('button',{name:t('openOst'),exact:true}).click();
  await expect(page.locator('.reading .sender > span')).toHaveText('<actual@example.invalid>');
  await page.evaluate(()=>{
    const wire=window.chrome.webview,send=wire.postMessage.bind(wire);
    wire.postMessage=m=>m.op==='copy_choice'?window.chosen=m:send(m);
    window.copyMenu=ticket=>window.listeners.forEach(fn=>fn({data:{id:0,status:'copy_menu',
      data:{ticket,x:150,y:120,labels:['Copy','Copy link']}}}));
    window.copyMenu(5);
  });
  await page.getByRole('menuitem',{name:'Copy link'}).click();
  expect(await page.evaluate(()=>window.chosen)).toMatchObject({ticket:5,choice:2});
  await page.evaluate(()=>window.copyMenu(6));
  await expect(page.getByRole('menuitem',{name:'Copy',exact:true})).toBeFocused();
  await page.keyboard.press('Escape');
  expect(await page.evaluate(()=>window.chosen)).toMatchObject({ticket:6,choice:0});
  await page.evaluate(()=>window.listeners.forEach(fn=>fn({data:{id:0,status:'close_busy'}})));
  await expect(page.locator('.file-toast')).toContainText(t('viewer_busy'));
  await expect(page.locator('.reading .sender > span')).toHaveText('<actual@example.invalid>');
  const save=async()=>{
    await page.getByRole('button',{name:t('saveMail'),exact:true}).click();
    await page.getByRole('menuitem',{name:t('saveEml'),exact:true}).click();
  };
  await save();
  await expect(page.locator('.file-toast[data-level="alert"]')).toContainText(t('mailUnsupported'));
  await page.locator('.file-toast[data-level="alert"]').locator('summary').click();
  await expect(page.locator('.file-toast[data-level="alert"]')).toContainText('eml_export.charset');
  await expect(page.getByText(t('mailSaved'),{exact:true})).toHaveCount(0);
  await page.evaluate(()=>window.exportReply={status:'ok',data:{format:'eml',bytes:300}});
  await save();
  await expect(page.locator('.file-toast')).toContainText(t('mailSaved'));
  await expect(page.locator('.file-toast[data-level="alert"]')).toHaveCount(0);
  await page.evaluate(()=>window.exportReply={status:'ok',data:{format:'eml',bytes:300,notices:['eml_export.address_non_smtp','eml_export.address_resolution_incomplete','eml_export.rtf_body']}});
  await save();
  await expect(page.locator('.file-toast[data-level="warning"]')).toContainText(t('mailSavedWithNotes'));
  await expect(page.locator('.file-toast')).toContainText(t('mailAddressNonSmtp'));
  await expect(page.locator('.file-toast')).toContainText(t('mailAddressResolutionIncomplete'));
  await expect(page.locator('.file-toast')).toContainText(t('mailRtfBody'));
  await page.evaluate(()=>window.exportReply={status:'error',data:{code:'export.publish'}});
  await save();
  await expect(page.locator('.file-toast[data-level="alert"]')).toContainText(t('mailSaveFailed'));
  await page.getByRole('button',{name:t('dismissNotification'),exact:true}).click();
  await expect(page.locator('.file-toast')).toHaveCount(0);
  await page.getByRole('button',{name:'Synthetic.txt',exact:true}).click({button:'right'});
  await page.getByRole('menuitem',{name:t('attachmentSaveAs'),exact:true}).click();
  await expect(page.locator('.file-toast')).toContainText(t('attachmentSaved'));
  await page.evaluate(()=>window.attachmentReply={status:'exists',data:{}});
  await page.getByRole('button',{name:'Synthetic.txt',exact:true}).click({button:'right'});
  await page.getByRole('menuitem',{name:t('attachmentSaveAs'),exact:true}).click();
  await expect(page.locator('.file-toast[data-level="alert"]')).toContainText(t('attachmentExists'));
  expect(await page.evaluate(()=>window.counts)).toEqual([['launch',1],['mail',1],['mail',1],['attachment',1]]);
});

test('file toast success expires, errors persist, and locale changes do not revive closed results',async({page})=>{
  const bundle=await build({stdin:{contents:`import React,{useState} from 'react';import {createRoot} from 'react-dom/client';
    import {FluentProvider,webLightTheme} from '@fluentui/react-components';
    import {FileNotifications} from './src/FileNotifications.jsx';import {translate} from './src/locale.mjs';
    function Example(){const [value,setValue]=useState(null),[lang,setLang]=useState('en');
      window.notify=setValue;window.setLocale=setLang;return <FluentProvider theme={webLightTheme}>
        <FileNotifications value={value} t={translate(lang)}/></FluentProvider>;}
    createRoot(document.getElementById('root')).render(<Example/>);`,
    resolveDir:fileURLToPath(new URL('../',import.meta.url)),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.setContent('<div id="root"></div>');await page.addScriptTag({content:bundle.outputFiles[0].text});
  await page.waitForFunction(()=>!!window.notify);
  await page.evaluate(()=>window.notify({key:'attachmentSaved',subject:'Synthetic.txt'}));
  const toast=page.locator('.file-toast');
  await expect(toast).toContainText(translate('en')('attachmentSaved'));
  await expect(toast).toHaveCount(0,{timeout:8000});
  await page.evaluate(()=>window.notify({key:'mailSaveFailed',level:'alert',code:'export.publish'}));
  await expect(toast).toHaveCount(1);
  await page.waitForTimeout(5500);
  await expect(toast).toHaveCount(1);
  await page.evaluate(()=>window.setLocale('zh-Hans'));
  await expect(toast).toContainText(translate('zh-Hans')('mailSaveFailed'));
  await page.evaluate(()=>window.notify({key:'pdfFailed',args:[2,5],level:'alert',code:'export.destination_changed'}));
  await expect(toast).toContainText(translate('zh-Hans')('pdfFailed',2,5));
  await expect(toast).toContainText(translate('zh-Hans')('destination_changed'));
  await expect(toast).toHaveCount(1);
  await page.getByRole('button',{name:translate('zh-Hans')('dismissNotification'),exact:true}).click();
  await expect(toast).toHaveCount(0);
  await page.evaluate(()=>window.setLocale('en'));
  await expect(toast).toHaveCount(0);
  await page.evaluate(()=>window.notify({key:'attachmentSaved',subject:'Synthetic.txt'}));
  await expect(toast).toContainText(translate('en')('attachmentSaved'));
  await page.evaluate(()=>window.notify({key:'mailSavedWithNotes',level:'warning',notices:['mailSourceRecord']}));
  await expect(toast).toContainText(translate('en')('mailSourceRecord'));
  await page.waitForTimeout(5500);
  await expect(toast).toHaveCount(1);
  await page.evaluate(()=>window.setLocale('zh-Hans'));
  await expect(toast).toContainText(translate('zh-Hans')('mailSourceRecord'));
});

for (const hasMsg of [false, true])
test('single-mail save dispatches the selected format and cancels when MSG capability is '+hasMsg,async({page})=>{
  const t=translate('zh-Hans');
  const bundle=await build({stdin:{contents:`import React,{useState} from 'react';import {createRoot} from 'react-dom/client';
    import {Letter} from './src/Letter.jsx';import {translate} from './src/locale.mjs';
    window.actions=[];
    function Example(){const [saving,setSaving]=useState(false);return <Letter
      item={{id:42,person:'Synthetic sender',subject:'Synthetic subject'}} t={translate('zh-Hans')} lang="zh-Hans"
      canExportMsg={window.hasMsg} savingMail={saving} onSaveMail={format=>{window.actions.push({op:'save_mail',nid:42,format});setSaving(true);}}
      onCancelSave={()=>{window.actions.push({op:'cancel_mail_save'});setSaving(false);}}/>;}
    createRoot(document.getElementById('root')).render(<Example/>);`,
    resolveDir:fileURLToPath(new URL('../',import.meta.url)),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.setContent('<div id="root"></div>');
  await page.evaluate(value=>window.hasMsg=value,hasMsg);
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  const save=page.getByRole('button',{name:t('saveMail'),exact:true}),expected=[];
  for (const format of (hasMsg?['msg','eml']:['eml'])) {
    await save.click();
    const msg=page.getByRole('menuitem',{name:'MSG (*.msg)',exact:true});
    if(hasMsg) await expect(msg).toBeEnabled();
    else {
      await expect(msg).toHaveCount(0);
      await expect(page.getByRole('menuitem',{name:t('saveMsgPending')})).toBeDisabled();
    }
    await (format==='msg'?msg:page.getByRole('menuitem',{name:t('saveEml'),exact:true})).click();
    await expect(save).toBeDisabled();
    await page.getByRole('button',{name:t('cancelMailSave')}).click();
    expected.push({op:'save_mail',nid:42,format},{op:'cancel_mail_save'});
    expect(await page.evaluate(()=>window.actions)).toEqual(expected);
  }
});
