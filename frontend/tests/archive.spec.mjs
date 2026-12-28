import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {archiveStrings} from '../src/archiveStrings.mjs';
import {languages} from '../src/locale.mjs';

test('PST tools localize preview, reset changed plans and show partial results',async({page})=>{
  for(const entries of Object.values(archiveStrings)){
    expect(entries).toHaveLength(10);
    expect(entries.every(x=>x.trim())).toBeTruthy();
  }
  const bundle=await build({stdin:{contents:`
    import {createRoot} from 'react-dom/client';
    import {ArchiveTools} from './src/ArchiveTools.jsx';
    import './src/controls.css';
    import {WorkspaceHints} from './src/WorkspaceHints.jsx';
    import {FluentProvider,webLightTheme} from '@fluentui/react-components';
    import {translate} from './src/locale.mjs';
    const root=createRoot(document.body.appendChild(document.createElement('div')));
    window.showTools=lang=>root.render(<FluentProvider theme={webLightTheme}><WorkspaceHints/><ArchiveTools key={lang} lang={lang} t={translate(lang)} close={()=>{}}/></FluentProvider>);
  `,loader:'jsx',resolveDir:process.cwd()},jsx:'automatic',bundle:true,write:false,outdir:'out'});
  await page.evaluate(()=>{
    let reply;
    const plan={volumes:[{name:'new-2023.pst',label:'2023',count:2,size:'300000'},{name:'new-2024.pst',label:'2024',count:1,size:'270000'}],
      selected:3,duplicates:0,excluded:0,undated:0,fai:0,results:[],space:'900000',available:'1000000'};
    window.chrome??={};
    window.chrome.webview={addEventListener:(_,fn)=>reply=fn,postMessage:m=>{
      const data=m.action==='folders'?{exit:0,sources:[{hash:'frozen'}],
          folders:[{nid:1,name:'Root',parent:1,normal:0},{nid:2,name:'Cache',parent:1,normal:7,mail_visible:false},
            {nid:3,name:'Empty',parent:1,normal:0,mail_visible:true},
            ...Array.from({length:65},(_,i)=>({nid:i+4,name:i===12?'LongFolder'.repeat(26)+'-Leaf':'F'+i,
              parent:i>0&&i<=12?i+3:1,normal:i+1,mail_visible:true}))]}:
        m.action==='preview'?{...plan,exit:0,digest:'fixed',timeZone:'Eastern Standard Time',
          uncertain:m.options.mode==='select'?2:0}:
        m.action==='execute'&&m.digest==='fixed'?{...plan,exit:1,completed:1,error:'collision',detail:'2',
          results:[{written:2,size:'299999'}]}:{paths:['mail.pst'],output:'new.pst'};
      if(m.action==='execute')window.confirmedOnly=m.confirmedOnly;
      reply({data:{id:m.id,status:'ok',data}});
    }};
  });
  await page.addStyleTag({content:bundle.outputFiles.find(f=>f.path.endsWith('.css')).text});
  await page.addScriptTag({content:bundle.outputFiles.find(f=>f.path.endsWith('.js')).text});
  for(const [i,lang] of languages.entries()){
    await page.evaluate(lang=>window.showTools(lang),lang);
    const dialog=page.getByRole('dialog',{name:archiveStrings.title[i]});
    const button=k=>dialog.getByRole('button',{name:archiveStrings[k][i],exact:true});
    await page.setViewportSize({width:480,height:530});
    await expect(button('split')).toHaveAttribute('aria-pressed','true');
    if(!i){
      await button('size').click();
      const size=dialog.getByRole('spinbutton');
      await size.fill('120');
      await size.press('ArrowUp');
      await expect(size).toHaveValue('121');
      await button('year').click();
    }
    const clock=dialog.locator('.archive-caption small').filter({hasText:archiveStrings.localTime[i]});
    await expect(clock).toHaveAttribute('data-hint',/\S/);
    await expect(dialog).not.toContainText('UTC');
    expect(await dialog.evaluate(el=>el.scrollWidth<=el.clientWidth&&
      el.querySelector('.archive-content').scrollWidth<=el.querySelector('.archive-content').clientWidth)).toBe(true);
    await page.setViewportSize({width:1080,height:720});
    await button('source').click();
    await button('preview').click();
    await expect(button('execute')).toBeEnabled();
    await expect(clock).toHaveAttribute('data-hint','Eastern Standard Time');
    if(!i){
      await clock.hover();
      await expect(dialog.getByRole('tooltip')).toHaveText('Eastern Standard Time');
      await page.keyboard.press('Escape');
      await expect(dialog.getByRole('tooltip')).toHaveCount(0);
      await expect(dialog).toBeVisible();
    }
    await expect(dialog.locator('.archive-volume bdi')).toHaveText(['new-2023.pst','new-2024.pst']);
    await button('edit').click();
    await button('month').click();
    await expect(button('month')).toHaveAttribute('aria-pressed','true');
    await expect(button('execute')).toHaveCount(0);
    await button('preview').click();
    await button('execute').click();
    await expect(dialog.getByRole('status')).toContainText(archiveStrings.partial[i]);
    await expect(dialog.getByRole('status')).toContainText('1/2');
    await expect(button('execute')).toHaveCount(0);
    await button('select').click();
    await button('source').click();
    const hide=dialog.getByLabel(archiveStrings.hideEmpty[i]);
    await expect(hide).toBeChecked();
    await expect(dialog.locator('section label').first()).toContainText('Root / F0');
    await expect(dialog.locator('section')).not.toContainText('Cache');
    await expect(dialog.locator('section input')).toHaveCount(64);
    await page.setViewportSize({width:1920,height:1010});
    const box=await dialog.boundingBox();
    expect(box.width/1920).toBeCloseTo(.8,1);
    expect(box.height/1010).toBeCloseTo(.8,1);
    const list=dialog.locator('section');
    expect(await dialog.evaluate(d=>getComputedStyle(d,'::backdrop').backdropFilter)).toBe('none');
    expect(await list.evaluate(el=>el.scrollHeight>el.clientHeight)).toBe(true);
    expect(await dialog.locator('.archive-content').evaluate(el=>el.scrollHeight<=el.clientHeight+1)).toBe(true);
    const body=dialog.getByLabel(archiveStrings.body[i],{exact:true});
    const query=dialog.getByLabel(archiveStrings.keyword[i],{exact:true});
    const heading=dialog.getByText(archiveStrings.keyword[i],{exact:true});
    const sender=dialog.getByLabel(archiveStrings.sender[i],{exact:true});
    await expect(clock).toHaveText(archiveStrings.localTime[i]+' · '+archiveStrings.inclusive[i]);
    const dates=dialog.locator('input[type=date]');
    await expect(dialog.locator('.archive-date span')).toHaveText([archiveStrings.chooseDate[i],archiveStrings.chooseDate[i]]);
    await dates.first().fill('2024-02-29');
    await dates.first().blur();
    await expect(dates.first()).toHaveAttribute('lang',lang);
    await expect(dialog.locator('.archive-date span').first()).toHaveText(
      new Intl.DateTimeFormat(lang,{dateStyle:'medium'}).format(new Date(2024,1,29)));
    if(i===0){
      await dialog.locator('.date-trigger').first().click();
      const panel=dialog.locator('.date-panel');
      await expect(panel).toBeInViewport();
      await expect(panel.locator('[title]')).toHaveCount(0);
      await expect(panel.getByRole('gridcell').first()).toBeVisible();
      await page.keyboard.press('Escape');
      await expect(panel).toBeHidden();
      await expect(dialog).toBeVisible();
    }
    await expect(sender).toHaveAttribute('placeholder',archiveStrings.senderHint[i]);
    await expect(query).toHaveAccessibleDescription(archiveStrings.keywordScope[i]+' '+archiveStrings.filterRule[i]);
    await expect(dialog.getByText(archiveStrings.keywordScope[i],{exact:true})).toBeVisible();
    const center=async el=>{const b=await el.boundingBox();return b.y+b.height/2;};
    expect(Math.abs(await center(body)-await center(heading))).toBeLessThan(4);
    await body.check();
    await query.fill('sample');
    await expect(body).toBeChecked();
    await expect(query).toHaveValue('sample');
    await expect(query).toHaveAccessibleDescription(archiveStrings.keywordBodyScope[i]+' '+archiveStrings.filterRule[i]);
    await expect(dialog.getByText(archiveStrings.keywordBodyScope[i],{exact:true})).toBeVisible();
    await body.uncheck();
    await expect(query).toHaveValue('sample');
    await expect(dialog.getByText(archiveStrings.keywordScope[i],{exact:true})).toBeVisible();
    expect((await list.boundingBox()).width).toBeGreaterThan(1400);
    expect((await list.boundingBox()).height).toBeGreaterThan(260);
    const deep=list.locator('label').nth(12);
    await expect(deep).toContainText('F10 / F11 / LongFolder');
    await expect(deep.locator('bdi')).toHaveText(/-Leaf$/);
    for(const [width,height] of [[1920,1010],[1366,768],[480,530]]){
      await page.setViewportSize({width,height});
      expect(await dialog.locator('.archive-content').evaluate(el=>el.scrollWidth<=el.clientWidth+1)).toBe(true);
      expect(await deep.evaluate(row=>{
        const name=row.querySelector('bdi'), count=row.querySelector('small');
        return name.scrollWidth<=name.clientWidth+1 && name.getBoundingClientRect().right<=count.getBoundingClientRect().left &&
          row.closest('section').scrollWidth<=row.closest('section').clientWidth;
      })).toBe(true);
    }
    await page.setViewportSize({width:1080,height:720});
    await dialog.locator('section input').first().check();
    await query.fill('sample 2');
    await expect(dialog.locator('section input').first()).toBeChecked();
    await dialog.getByRole('button',{name:'›'}).click();
    await expect(dialog.locator('section input')).toHaveCount(1);
    await dialog.getByRole('button',{name:'‹'}).click();
    await expect(dialog.locator('section input').first()).toBeChecked();
    await hide.uncheck();
    await expect(dialog.locator('section')).toContainText('Cache');
    await expect(dialog.locator('section')).toContainText('Empty');
    await expect(dialog.locator('section input').nth(3)).toBeChecked();
    await hide.check();
    await expect(dialog.locator('section input').first()).toBeChecked();
    await button('preview').click();
    await expect(dialog.getByRole('alert')).toContainText(archiveStrings.searchWarning[i].replace('{n}','2'));
    await expect(button('execute')).toBeDisabled();
    const confirm=dialog.getByLabel(archiveStrings.confirmedOnly[i],{exact:true});
    await confirm.check();
    await expect(button('execute')).toBeEnabled();
    await button('edit').click();
    await button('preview').click();
    await expect(confirm).not.toBeChecked();
    await confirm.check();
    await button('execute').click();
    expect(await page.evaluate(()=>window.confirmedOnly)).toBe(true);
  }
});
