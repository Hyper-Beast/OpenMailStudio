import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {languages,translate} from '../src/locale.mjs';
const t=translate('zh-Hans');

test('only a recoverable open failure offers a modal; Escape and Cancel do not open or scan',async({page})=>{
  await page.addInitScript(()=>{
    Object.defineProperty(navigator,'languages',{value:['zh-CN']});
    let on;window.recoverable=false;window.actions=[];
    window.chrome={webview:{addEventListener:(_,cb)=>on=cb,postMessage:m=>{
      window.actions.push(m.op);
      const fail=m.op==='pick', data=fail?{kind:'corrupt',code:'browse.index',recoverable:window.recoverable,source_name:'broken.pst'}:
        {};
      queueMicrotask(()=>{
        on({data:{id:m.id,status:fail?'error':'ok',data,session:0}});
        if(fail)on({data:{id:0,status:'closed',data:{},session:1}});
      });
    }}};
  });
  await page.goto('about:blank');await page.setContent('<div id="root"></div>');
  const bundle=await build({entryPoints:['src/Desktop.jsx'],bundle:true,write:false,jsx:'automatic',format:'iife',
    define:{__OPENMAILSTUDIO_VERSION__:'"test"'},loader:{'.css':'empty','.png':'dataurl'}});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  const open=page.locator('[data-launch=openOst]'),dialog=page.getByRole('alertdialog');
  await open.click();await expect(page.locator('.file-toast-title')).toContainText(t('mailboxDamaged'));await expect(dialog).toHaveCount(0);
  await page.evaluate(()=>window.recoverable=true);
  for(const how of ['Escape','Cancel','accept']) {
    await open.click();await expect(dialog).toHaveAccessibleName(t('mailboxDamaged'));await expect(dialog).toContainText('broken.pst');
    const cancel=dialog.getByRole('button',{name:t('dialogCancel')});await expect(cancel).toBeFocused();
    if(how==='Escape')await page.keyboard.press('Escape');
    else if(how==='Cancel')await cancel.click();
    else await dialog.getByRole('button',{name:t('openRecovery')}).click();
    await expect(dialog).toHaveCount(0);
    await expect(page.locator('.launch-error')).toHaveCount(0);
    expect(await page.evaluate(()=>window.actions.filter(op=>op.startsWith('recovery_')))).toEqual(how==='accept'?['recovery_failed']:[]);
  }
});

test('recovery waits for Start, cancels a scan, and never shows results for a replaced source',async({page})=>{
  await page.setViewportSize({width:420,height:620});
  await page.route('http://workspace.test/recovery.html',r=>r.fulfill({contentType:'text/html',body:'<div id="root"></div>'}));
  await page.addInitScript(()=>{
    let on,pendingScan,revision=1;
    const source=()=>({lang:'zh-Hans',revision,source:revision===1?'':'selected-'+revision+'.pst'});
    window.ops=[];
    const send=(id,status,data={})=>on({data:{id,session:revision,status,data}});
    window.chrome={webview:{addEventListener:(_,fn)=>on=fn,postMessage:m=>{
      window.ops.push(m);
      if(m.op==='recovery_info')send(m.id,'ok',source());
      if(m.op==='recovery_pick'){++revision;send(0,'recovery_source',source());send(m.id,'ok',source());}
      if(m.op==='recovery_cancel'){send(pendingScan,'canceled');send(0,'closed');send(m.id,'ok');}
      if(m.op==='recovery_scan'){pendingScan=m.id;}
      if(m.op==='review_page'){
        const {offset,count}=m,total=window.review.length;
        if(window.holdReview)window.releaseReview=()=>send(m.id,'ok',{offset,total,items:window.review.slice(offset,offset+count)});
        else send(m.id,'ok',{offset,total,items:window.review.slice(offset,offset+count)});
      }
      if(m.op==='rebuild_pst')send(m.id,'error',{code:'recovery.low_space',ticket:m.id,available:3*2**30,estimated:5*2**30,destination:'D:/new.pst'});
      if(m.op==='retry_pst_space')send(m.id,'ok',{destination:'D:/new.pst'});
    }}};
    window.progress=(step,completed,total)=>send(pendingScan,'progress',{phase:'recovery_scan',step,completed,total});
    window.relabel=lang=>send(0,'recovery_source',{...source(),lang});
    window.finishScan=(confirmed=0,extra={},review=[])=>{
      window.review=review;
      send(pendingScan,'ok',{source_kind:'pst',review_count:review.length,recovery:{
        confirmed,ambiguous:1,unreadable:2,ambiguous_pages:1,missing_pages:2,bad_blocks:0,...extra}});
    };
  });
  await page.goto('http://workspace.test/recovery.html');
  const bundle=await build({entryPoints:['src/Desktop.jsx'],outdir:'test-assets',bundle:true,write:false,jsx:'automatic',format:'iife',
    define:{__OPENMAILSTUDIO_VERSION__:'"test"'},loader:{'.png':'dataurl'}});
  await page.addStyleTag({content:bundle.outputFiles.find(o=>o.path.endsWith('.css')).text});
  await page.addScriptTag({content:bundle.outputFiles.find(o=>o.path.endsWith('.js')).text});
  const scan=page.getByRole('button',{name:t('startRecovery')}),pick=page.locator('[data-pick=pst]');
  await expect(scan).toBeDisabled();await pick.click();await expect(scan).toBeEnabled();
  expect(await page.evaluate(()=>window.ops.map(m=>m.op))).toEqual(['recovery_info','recovery_pick']);
  await scan.click();
  const bar=page.getByRole('progressbar');
  await expect(bar).toHaveAttribute('aria-valuenow','0');
  for(const [step,completed,total,percent] of [[1,4e9,8e9,10],[2,2,4,30],[3,2,4,50],[4,3,4,75],[5,2,8,85],[5,8,8,99]]){
    await page.evaluate(args=>window.progress(...args),[step,completed,total]);
    await expect(bar).toHaveAttribute('aria-valuenow',String(percent));
    await expect(page.getByRole('status')).toContainText(percent+'%');
  }
  await expect(pick).toBeDisabled();await page.getByRole('button',{name:t('dialogCancel')}).click();
  await expect(scan).toBeEnabled();await expect(pick).toContainText('selected-2.pst');
  await scan.click();await expect(bar).toHaveAttribute('aria-valuenow','0');await page.evaluate(()=>window.finishScan());
  await expect(page.getByText(t('noRecoveryMail'))).toBeVisible();
  await expect(page.getByRole('button',{name:t('rebuildPst')})).toBeDisabled();
  await expect(page.getByRole('button',{name:t('previewRecovery')})).toBeDisabled();
  await page.locator('summary').click();await expect(page.getByText(t('recoveryPages',1,2,0))).toBeVisible();
  expect(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth)).toBe(true);
  await pick.click();await expect(pick).toContainText('selected-3.pst');
  await expect(page.locator('.recovery-results')).toHaveCount(0);await expect(scan).toBeEnabled();
  await scan.click();await page.evaluate(()=>window.finishScan(1));
  await expect(page.getByText(t('incompleteHint'))).toBeVisible();await expect(page.getByText(t('rebuildTreeScope'))).toBeVisible();
  const save=page.getByRole('button',{name:t('rebuildPst')});
  await save.click();const warning=page.getByRole('alertdialog',{name:t('spaceWarning')});
  await expect(warning).toContainText('5 GiB');await expect(warning).toContainText('3 GiB');
  await warning.getByRole('button',{name:t('dialogCancel')}).click();
  expect(await page.evaluate(()=>window.ops.some(m=>m.op==='retry_pst_space'))).toBe(false);
  await save.click();await warning.getByRole('button',{name:t('trySave')}).click();
  await expect(page.getByRole('alertdialog',{name:t('rebuiltPst')})).toContainText('D:/new.pst');
  await page.getByRole('button',{name:t('notNow')}).click();
  await page.getByRole('radio',{name:t('deepMode')}).check();
  await expect(save).toHaveCount(0);
  await page.getByRole('checkbox',{name:t('keepBody')}).check();
  await scan.click();
  await expect(page.getByRole('radio',{name:t('deletedMode')})).toBeDisabled();
  expect(await page.evaluate(()=>window.ops.at(-1))).toMatchObject({op:'recovery_scan',recovery_mode:'deep',keep_partial:true});
  await page.evaluate(()=>window.finishScan(132008,{reconstructed:true,corrected_bits:1,repaired_attachments:1,partial:1},
    [{nid:36,subject:'Review this attachment',reason:'link'},{nid:68,subject:'x'.repeat(256),reason:'bit'},
      {nid:100,subject:'',reason:'body'},{nid:132,subject:'Unreadable payload',reason:'unreadable'},
      {nid:164,subject:'Skipped item',reason:'write'},
      ...Array.from({length:32},(_,i)=>({nid:196+32*i,subject:'Index item '+i,reason:'index'}))]));
  await expect(page.getByText(t('reconstructedIndex'))).toBeVisible();
  await expect(page.getByText(t('recoveryBit',1))).toBeVisible();
  await expect(page.getByText(t('recoveryLink',1))).toBeVisible();
  expect(await page.evaluate(()=>window.ops.some(m=>m.op==='review_page'))).toBe(false);
  const review=page.locator('.recovery-review');
  await review.locator('summary').click();
  await expect(review.locator('li')).toHaveCount(12);
  for(const key of ['reviewLink','reviewBit','reviewBody','reviewUnreadable','reviewWrite','reviewIndex','viewer_no_subject'])
    await expect(review).toContainText(t(key));
  await expect(page.getByText('Review this attachment')).toBeVisible();
  await expect(page.getByText('NID 0x24')).toBeVisible();
  expect(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth)).toBe(true);
  const next=review.getByRole('button',{name:t('next')}),previous=review.getByRole('button',{name:t('previous')});
  await expect(previous).toBeDisabled();
  for(let i=0;i<3;i++)await next.click();
  await expect(review.locator('li')).toHaveCount(1);
  await expect(review).toContainText('Index item 31');
  await expect(next).toBeDisabled();
  for(const lang of [...languages,'zh-Hans']){
    await page.evaluate(lang=>window.relabel(lang),lang);
    await expect(page.locator('html')).toHaveAttribute('lang',lang);
    await expect(review).toContainText('Index item 31');
    await expect(review).toContainText(translate(lang)('reviewIndex'));
    const counts=page.locator('.recovery-results dd');
    await expect(counts.first()).toHaveText((132008).toLocaleString(lang));
    expect(await counts.evaluateAll(nodes=>nodes.every(el=>el.scrollWidth<=el.clientWidth+1)),lang).toBe(true);
    expect(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),lang).toBe(true);
  }
  expect(await page.evaluate(()=>window.ops.filter(m=>m.op==='review_page').length)).toBe(4);
  await previous.click();
  await expect(review).toContainText('Index item 19');
  await page.evaluate(()=>window.holdReview=true);
  await previous.click();
  await expect(review.getByRole('status')).toBeVisible();
  await page.getByRole('radio',{name:t('deletedMode')}).check();
  await page.evaluate(()=>window.releaseReview());
  await expect(review).toHaveCount(0);
  await expect(page.getByText(t('reconstructedIndex'))).toHaveCount(0);
  await expect(page.getByText('Review this attachment')).toHaveCount(0);
  await expect(page.getByRole('checkbox',{name:t('keepBody')})).not.toBeChecked();
  await scan.click();
  expect(await page.evaluate(()=>window.ops.at(-1))).toMatchObject({op:'recovery_scan',recovery_mode:'deleted',keep_partial:false});
});
