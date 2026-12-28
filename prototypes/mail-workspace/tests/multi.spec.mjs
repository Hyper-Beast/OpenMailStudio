import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {languages} from '../src/locale.mjs';
import {workspaceText} from '../src/workspaceStrings.mjs';

async function mountWorkspace(page,attachmentPresets){
  const bundle=await build({stdin:{contents:`
    import {useState} from 'react';
    import {createRoot} from 'react-dom/client';
    import {MultiWorkspace} from './src/MultiWorkspace.jsx';
    import './src/workspace.css';
    import './src/controls.css';
    import {translate} from './src/locale.mjs';
    const root=createRoot(document.body.appendChild(document.createElement('div')));
    const sources=['1','2'].map(id=>({id,name:'same.pst',inScope:false,state:'suspended'}));
    const initial={sources,rows:[],busy:false,saving:false,matches:0,offset:0,selected:0,report:{},counts:{},current:'2',job:'0',revision:'1'};
    let presets=[];
    window.chrome.webview.postMessage=m=>{
      const reply=data=>window.respond({data:{id:m.id,status:'ok',data}});
      if(m.op==='column_layout'){
        window.layouts??={};
        if(m.widths)window.layouts[m.view]=m.widths;
        return reply(window.layouts[m.view]||{});
      }
      if(m.op==='center_preset_list')return reply({presets:window.attachmentPresets??[
        {label:'#合同',name:JSON.stringify('合同*'),types:JSON.stringify(['pdf'])}
      ]});
      if(m.op.startsWith('preset_')){
        if(m.op==='preset_save')presets=[{name:m.name,...m.preset}];
        if(m.op==='preset_delete')presets=[];
        return reply({presets});
      }
      if(['preview','original'].includes(m.action)){window.hit=m;return reply({});}
      if(m.action==='add'){
        window.extend=m.extend;
        return reply({...initial,sources:[...sources,{...sources[0],id:'3'}]});
      }
      if(m.action==='clear_search'){window.lastQuery=undefined;return reply(initial);}
      if(m.action==='page'){
        (window.pageOffsets??=[]).push(m.offset);
        if(window.failPages>0){
          window.failPages--;
          return window.respond({data:{id:m.id,status:'busy'}});
        }
        if(window.pageOffsets.length>20&&window.limitPages)
          return window.respond({data:{id:m.id,status:'worker_failed'}});
      }
      if(m.action==='list'&&window.saving){
        window.polls=(window.polls||0)+1;
        if(window.polls<=window.failedPolls)return window.respond({data:{id:m.id,status:'busy'}});
        return reply(window.saving);
      }
      if(!['query','visibility','page'].includes(m.action))return reply({presets:[]});
      if(m.action==='query'){window.lastQuery=m;window.queries=(window.queries||0)+1;}
      const q=window.lastQuery;
      if(m.scope)window.visible=m.scope;
      const ids=q.scope.filter(id=>window.visible.includes(id)),offset=m.offset||0;
      const matches=ids.length*(window.perSource||1);
      const rows=Array.from({length:Math.min(window.pageSize||100,matches-offset)},(_,i)=>{
        const source=ids[(offset+i)%ids.length];
        const ref=window.perSource?String(offset+i+1):'900719925474099'+source;
        const folder=offset+i===150?'客户订单与年度财务报表归档':'Inbox';
        return {source,title:'subject',subject:'Original message',supported:true,folder,ref,date:'0'};
      });
      const response={...initial,rows,offset,job:String(window.queries),revision:'2',matches,attachments:q.kind==='attachments',
        sources:sources.map(s=>({...s,state:'complete',matches:1,scanned:1,inScope:q.scope.includes(s.id),hidden:!ids.includes(s.id)}))};
      if(m.action==='page'&&window.holdPage){
        window.holdPage=false;
        window.releasePage=patch=>reply({...response,...patch});
        return;
      }
      reply(response);
    };
    function App({lang}){
      const [data,update]=useState(initial);
      window.beginSave=()=>update(window.saving={...data,busy:true,saving:true});
      return <MultiWorkspace {...{data,update,lang}} t={translate(lang)} activateSource={p=>window.hit=p}/>;
    }
    window.show=lang=>root.render(<App lang={lang}/>);
  `,loader:'jsx',resolveDir:process.cwd()},jsx:'automatic',bundle:true,write:false,outdir:'out'});
  await page.evaluate(presets=>{
    window.attachmentPresets=presets;
    window.chrome??={};
    window.chrome.webview={addEventListener:(_,fn)=>window.respond=fn};
  },attachmentPresets);
  await page.setViewportSize({width:480,height:600});
  await page.addStyleTag({content:'body{margin:0}body>div{height:100vh} *{box-sizing:border-box}'+bundle.outputFiles.find(f=>f.path.endsWith('.css')).text});
  await page.addScriptTag({content:bundle.outputFiles.find(f=>f.path.endsWith('.js')).text});
  await page.evaluate(()=>window.show('zh-Hans'));
}

test.describe('local date boundaries',()=>{
  test.use({timezoneId:'America/Sao_Paulo'});
  test('mail and attachment end dates exclude the next day after a midnight clock change',async({page})=>{
    await mountWorkspace(page);
    const start=Date.UTC(2018,10,4,3)+11644473600000,end=Date.UTC(2018,10,5,2)+11644473600000;
    for(const kind of ['mail','attachments']){
      await page.locator('[data-kind='+kind+']').click();
      await page.locator('.multi-date').click();
      const dates=page.locator('.multi-conditions input[type=date]');
      await dates.first().fill('2018-11-04');
      await dates.last().fill('2018-11-04');
      await page.locator('[data-ws=search]').click();
      const q=await page.evaluate(()=>window.lastQuery);
      expect.soft(q).toMatchObject(kind==='mail'?{criteria:{dateMin:start,dateEnd:end}}:{filter:{from:start,to:end}});
    }
  });
});

async function shortPages(page,size,failures=0){
  await mountWorkspace(page);
  await page.setViewportSize({width:1280,height:1050});
  await page.evaluate(([limit,errors])=>{
    window.perSource=500000;
    window.pageSize=limit;
    window.limitPages=true;
    window.failPages=errors;
  },[size,failures]);
  await page.locator('[data-kind=attachments]').click();
  await page.locator('[data-ws=search]').click();
  const grid=page.locator('.multi-table');
  await expect(grid.locator('table')).toHaveAttribute('aria-rowcount','1000001');
  return grid;
}

test('a short workspace leaves a full result row below the sticky heading',async({page})=>{
  await mountWorkspace(page);
  // A 200% display can leave 537 x 330 CSS pixels after the rail and footer.
  await page.setViewportSize({width:577,height:365});
  await page.addStyleTag({content:'body>div{width:537px;height:330px}'});
  await page.evaluate(()=>window.perSource=100256);
  const grid=page.locator('.multi-table');
  for(const kind of ['mail','attachments']){
    await page.locator('[data-kind='+kind+']').click();
    if(kind==='mail')await page.locator('.multi-query').fill('subject');
    await page.locator('[data-ws=search]').click();
    await expect(grid.locator('table')).toHaveAttribute('aria-rowcount','200513');
    await expect.poll(()=>grid.evaluate(el=>el.clientHeight-el.querySelector('thead').offsetHeight))
      .toBeGreaterThanOrEqual(kind==='mail'?64:88);
    for(const index of [2,200513]){
      await grid.evaluate((el,i)=>el.scrollTop=i===2?0:el.scrollHeight,index);
      const hit=grid.locator('tr[aria-rowindex="'+index+'"] button.hit');
      await hit.click();
      expect(await page.evaluate(()=>window.hit.ref)).toBe(String(index-1));
    }
    for(const lang of languages){
      await page.evaluate(lang=>window.show(lang),lang);
      const view=page.getByRole('main',{name:workspaceText(lang,'workspace')});
      await expect(view).toBeVisible();
      const usable=await view.locator('.multi-table').evaluate(el=>
        el.clientHeight-el.querySelector('thead').offsetHeight>=el.querySelector('tbody tr').offsetHeight);
      expect(usable,lang).toBe(true);
    }
  }
});

test('a short final page stays visible without oscillating between offsets',async({page})=>{
  const grid=await shortPages(page,14);
  await grid.evaluate(el=>el.scrollTop=el.scrollHeight);
  await expect(grid.locator('tr[aria-rowindex="1000001"]')).toBeInViewport();
  await grid.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
  expect(await page.evaluate(()=>window.pageOffsets.length)).toBeLessThanOrEqual(3);
  await grid.evaluate(el=>el.scrollTop=0);
  await expect(grid.locator('tr[aria-rowindex="2"]')).toBeInViewport();
});

test('a multi-mailbox viewport can span several byte-limited pages',async({page})=>{
  const grid=await shortPages(page,4);
  await expect(grid.locator('tr[aria-rowindex="9"]')).toBeInViewport();
  await grid.evaluate(el=>el.scrollTop=el.scrollHeight);
  await expect(grid.locator('tr[aria-rowindex="1000001"]')).toBeInViewport();
  await expect(grid.locator('tr[aria-rowindex="999994"]')).toBeInViewport();
  expect(await grid.locator('tbody tr').count()).toBeLessThan(20);
});

test('a late page cannot replace a newer query or trigger another read',async({page})=>{
  const grid=await shortPages(page,14);
  await grid.evaluate(el=>{window.holdPage=true;window.pageSize=3;el.scrollTop=el.scrollHeight;});
  await page.waitForFunction(()=>!!window.releasePage);
  await page.evaluate(()=>{window.perSource=1;});
  await page.locator('[data-ws=search]').click();
  await expect(grid.locator('table')).toHaveAttribute('aria-rowcount','3');
  await page.evaluate(()=>window.releasePage());
  await grid.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
  await expect(grid.locator('tbody tr')).toHaveCount(2);
  expect(await page.evaluate(()=>[window.queries,window.pageOffsets.length])).toEqual([2,1]);
});

test('a mismatched or empty page cannot be appended to the visible rows',async({page})=>{
  const grid=await shortPages(page,14);
  for(const patch of [{revision:'different'},{rows:[]}]){
    await grid.evaluate(el=>{window.holdPage=true;window.releasePage=null;window.pageSize=3;el.scrollTop=el.scrollHeight;});
    await page.waitForFunction(()=>!!window.releasePage);
    await page.evaluate(patch=>window.releasePage(patch),patch);
    await expect(page.getByRole('alert')).toBeVisible();
    await expect(grid.locator('tbody tr').first()).toHaveAttribute('aria-rowindex','2');
    await grid.evaluate(el=>{window.pageSize=14;el.scrollTop=0;});
    await expect(grid.locator('tr[aria-rowindex="2"]')).toBeInViewport();
    await grid.evaluate(el=>el.scrollTop=el.scrollHeight);
    await expect(grid.locator('tr[aria-rowindex="1000001"]')).toBeInViewport();
    await expect(page.getByRole('alert')).toHaveCount(0);
    await grid.evaluate(el=>el.scrollTop=0);
    await expect(grid.locator('tr[aria-rowindex="2"]')).toBeInViewport();
  }
  expect(await page.evaluate(()=>window.queries)).toBe(1);
});

test('transient page failures recover without rerunning the multi-mailbox query',async({page})=>{
  const grid=await shortPages(page,100,2);
  await grid.evaluate(el=>el.scrollTop=el.scrollHeight);
  await expect(grid.locator('tr[aria-rowindex="1000001"]')).toBeInViewport({timeout:2500});
  expect(await page.evaluate(()=>[window.queries,window.pageOffsets])).toEqual([1,[999900,999900,999900]]);
  await expect(page.getByRole('alert')).toHaveCount(0,{timeout:1000});
});

test('a persistent page failure stops retrying until the user scrolls again',async({page})=>{
  const grid=await shortPages(page,100,99);
  await grid.evaluate(el=>el.scrollTop=el.scrollHeight);
  await expect(page.getByRole('alert')).toBeVisible();
  await grid.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
  expect(await page.evaluate(()=>window.pageOffsets)).toEqual([999900,999900,999900]);
  await grid.evaluate(el=>{window.failPages=0;el.scrollTop=0;});
  await expect(grid.locator('tr[aria-rowindex="2"]')).toBeInViewport();
  await grid.evaluate(el=>el.scrollTop=el.scrollHeight);
  await expect(grid.locator('tr[aria-rowindex="1000001"]')).toBeInViewport();
  await expect(page.getByRole('alert')).toHaveCount(0,{timeout:1000});
  expect(await page.evaluate(()=>[window.queries,window.pageOffsets.length])).toEqual([1,4]);
});

test('a transient status failure does not strand a multi-mailbox export',async({page})=>{
  await mountWorkspace(page);
  await page.locator('[data-kind=attachments]').click();
  await page.locator('[data-ws=search]').click();
  await expect(page.locator('.hit')).toHaveCount(2);
  await page.evaluate(()=>{
    window.failedPolls=2;
    window.beginSave();
    window.saving={...window.saving,busy:false,saving:false,report:{saved:2,remaining:0}};
  });
  await expect(page.locator('.multi-summary')).toContainText('正在保存附件');
  await expect(page.locator('.multi-report')).toBeVisible();
  await expect(page.locator('.multi-report span').first()).toContainText('2');
  await expect(page.locator('[data-ws=search]')).toBeEnabled();
  await expect(page.getByRole('alert')).toHaveCount(0);
  expect(await page.evaluate(()=>[window.polls,window.queries])).toEqual([3,1]);
});

test('invalid multi-mailbox queries do not replace the last results',async({page})=>{
  await mountWorkspace(page);
  const box=page.locator('.multi-query');
  await box.fill('invoice');
  await box.press('Enter');
  await expect(page.locator('.hit')).toHaveCount(2);
  for(const query of ['文'.repeat(86),'one '.repeat(17)]){
    await box.fill(query);
    await box.press('Enter');
    expect(await page.evaluate(()=>window.queries)).toBe(1);
    await expect(page.getByRole('alert')).toBeVisible();
    await expect(page.locator('.hit')).toHaveCount(2);
  }
  await box.fill('文'.repeat(85));
  await box.press('Enter');
  await expect(page.getByRole('alert')).toHaveCount(0);
  expect(await page.evaluate(()=>window.queries)).toBe(2);
});

test('invalid attachment presets leave the current search and its results intact',async({page})=>{
  await mountWorkspace(page,[
    {label:'#removed',types:JSON.stringify(['@gone'])},
    {label:'#invalid',subject:JSON.stringify({value:'wrong type'})},
    {label:'#date',start:JSON.stringify('2026-02-30')},
  ]);
  await page.locator('[data-kind=attachments]').click();
  const box=page.locator('.multi-query');
  await box.fill('invoice');
  await box.press('Enter');
  await expect(page.locator('.hit')).toHaveCount(2);
  for(const name of ['removed','invalid','date']){
    await page.locator('.multi-saved').click();
    await page.locator('[data-field="#'+name+'"]').click();
    expect(await page.evaluate(()=>window.queries)).toBe(1);
    await expect(page.getByRole('alert')).toBeVisible();
    await expect(box).toHaveValue('invoice');
    await expect(page.locator('.hit')).toHaveCount(2);
  }
});

test('saved attachment filters outside the quick choices stay visible and removable',async({page})=>{
  await mountWorkspace(page,[{label:'#archive',types:JSON.stringify(['archives']),sensitive:'true'}]);
  await page.locator('[data-kind=attachments]').click();
  await page.locator('.multi-saved').click();
  await page.locator('[data-field="#archive"]').click();
  expect(await page.evaluate(()=>window.lastQuery.filter)).toMatchObject({types:['archives'],sensitive:true});
  const active=page.locator('.multi-format[aria-pressed=true]');
  await expect(active).toHaveCount(2);
  await active.first().click();
  await active.first().click();
  await page.locator('[data-ws=search]').click();
  expect(await page.evaluate(()=>window.lastQuery.filter)).toMatchObject({types:[],sensitive:false});
});

test('workspace keeps the selected source and frozen range across languages and keyboard use',async({page})=>{
  await mountWorkspace(page);
  const box=page.locator('.multi-query'),first=page.locator('aside input').first();
  const body=page.locator('.multi-body-option input');
  const count=page.locator('.multi-scope span'),second=page.locator('aside input').nth(1);
  await expect(page.locator('.multi-scope strong')).toHaveText('搜索范围');
  await expect(page.locator('.multi-scope button')).toHaveCount(1);
  await expect(count).toBeVisible();
  await expect(count).toHaveText('2 / 2');
  await expect(box).toHaveAttribute('placeholder','搜索主题、发件人或收件人');
  await body.check();
  await expect(box).toHaveAttribute('placeholder','搜索主题、发件人、收件人或正文');
  await expect(box).toHaveAccessibleName('搜索主题、发件人、收件人或正文');
  await body.uncheck();
  await expect(box).toHaveAttribute('placeholder','搜索主题、发件人或收件人');
  const saved=page.locator('.saved-searches');
  await expect(saved.locator('.preset-save-trigger')).toHaveAccessibleName('保存当前搜索条件');
  await expect(saved.locator('.preset-list-trigger')).toHaveAccessibleName('已保存的搜索条件');
  await expect(saved.locator('select')).toHaveCount(0);
  await saved.locator('.preset-list-trigger').click();
  await expect(saved.locator('.preset-panel')).toContainText('还没有保存过搜索条件');
  await page.keyboard.press('Escape');
  await box.fill('发票');
  await body.check();
  await saved.locator('.preset-list-trigger').click();
  await saved.locator('.preset-empty button').click();
  await expect(saved.locator('.preset-panel')).toHaveAccessibleName('保存当前搜索条件');
  await expect(saved.locator('.preset-submit')).toHaveText('保存条件');
  await expect(saved.locator('.preset-note')).toContainText('只保存搜索条件，不保存搜索结果。');
  expect(await saved.locator('.preset-panel').evaluate(el=>el.scrollWidth<=el.clientWidth)).toBe(true);
  const name=saved.getByLabel('条件名称');
  await expect(name).toHaveValue(/发票/);
  await expect(saved.locator('.preset-preview')).toContainText('包含正文');
  await name.fill('财务报销');
  await name.press('Enter');
  await expect(saved.locator('.preset-use')).toContainText('财务报销');
  await expect(saved.locator('.preset-use')).toContainText('发票');
  await expect(saved.locator('.preset-success')).toContainText('已保存搜索条件 · 财务报销');
  if(process.env.PRESET_SCREENSHOT)await saved.locator('.preset-panel').screenshot({path:process.env.PRESET_SCREENSHOT});
  await page.keyboard.press('Escape');
  await box.fill('其他');
  await body.uncheck();
  await saved.locator('.preset-save-trigger').click();
  await name.fill('财务报销');
  await expect(saved.locator('.preset-submit')).toBeDisabled();
  await page.keyboard.press('Escape');
  await first.uncheck();
  await second.uncheck();
  await saved.locator('.preset-list-trigger').click();
  await expect(saved.locator('.preset-use')).toBeDisabled();
  await page.keyboard.press('Escape');
  await second.check();
  await saved.locator('.preset-list-trigger').click();
  await expect(saved.locator('.preset-use span').last()).toHaveText('搜索');
  await saved.locator('.preset-use').click();
  await expect(box).toHaveValue('发票');
  await expect(body).toBeChecked();
  expect(await page.evaluate(()=>window.lastQuery)).toMatchObject({scope:['2'],query:'发票',body:true,kind:'mail'});
  expect(await page.evaluate(()=>window.queries)).toBe(1);
  await expect(page.locator('.multi-summary .issue')).toHaveCount(0);
  await first.check();
  await saved.locator('.preset-list-trigger').click();
  await saved.locator('.preset-remove').click();
  await saved.getByRole('button',{name:'取消'}).click();
  await saved.locator('.preset-remove').click();
  await saved.locator('.preset-confirm').click();
  await expect(saved.locator('.preset-use')).toHaveCount(0);
  await page.keyboard.press('Escape');
  await expect(saved.locator('.preset-panel')).toHaveCount(0);
  await page.locator('.multi-reset').click();
  await page.evaluate(()=>window.show('en'));
  await first.press('Space');
  await expect(count).toHaveText('1 / 2');
  await second.uncheck();
  await expect(count).toHaveText('0 / 2');
  await expect(page.locator('[data-ws=search]')).toBeDisabled();
  await box.fill('Recovery');
  await box.press('Enter');
  expect(await page.evaluate(()=>window.lastQuery)).toBeUndefined();
  await second.check();
  await expect(page.locator('[data-ws=search]')).toBeEnabled();
  await expect(count).toHaveText('1 / 2');
  await expect(page.locator('.multi-query')).toHaveAttribute('placeholder',/sender/i);
  await expect(page.locator('.multi-table table')).toHaveCount(0);
  await box.fill('Recovery');
  const field=page.locator('.multi-field');
  await field.press('Enter');
  await expect(page.getByRole('menuitemradio',{checked:true})).toHaveCount(1);
  await page.locator('[data-field=from]').click();
  await expect(box).toHaveValue('Recovery');
  await box.press('Enter');
  expect(await page.evaluate(()=>window.lastQuery)).toMatchObject({query:'',criteria:{from:'Recovery'}});
  await page.locator('.multi-add-field').click();
  await expect(page.locator('[data-field=from]')).toHaveCount(0);
  await page.locator('[data-field=subject]').click();
  const subject=page.locator('[data-condition=subject]');
  await subject.locator('input').fill('draft');
  await box.focus();
  await expect(subject.locator('input')).toHaveCount(0);
  await subject.getByRole('button',{name:/subject: draft/i}).click();
  await expect(subject.locator('input')).toBeFocused();
  await expect(subject.locator('input')).toHaveValue('draft');
  await page.locator('.multi-add-field').click();
  await page.locator('[data-field=to]').click();
  const recipient=page.locator('[data-condition=to]');
  await recipient.locator('input').fill('Sam');
  await subject.locator('.condition-value').click();
  await expect(recipient.locator('.condition-value')).toContainText('Sam');
  await recipient.locator('.condition-value').click();
  await expect(recipient.locator('input')).toBeFocused();
  await recipient.locator('input').fill('');
  await box.focus();
  await expect(recipient).toHaveCount(0);
  await subject.locator('.condition-value').press('Enter');
  await subject.locator('input').fill('budget');
  await subject.locator('input').dispatchEvent('keydown',{key:'Enter',isComposing:true});
  await expect(subject.locator('input')).toBeFocused();
  await subject.locator('input').press('Enter');
  expect(await page.evaluate(()=>window.lastQuery.criteria)).toEqual({from:'Recovery'});
  await expect(subject.locator('.condition-value')).toContainText('budget');
  await box.press('Enter');
  expect(await page.evaluate(()=>window.lastQuery.criteria)).toEqual({from:'Recovery',subject:'budget'});
  await subject.locator('.condition-remove').click();
  await expect(subject).toHaveCount(0);
  await field.click();
  await expect(page.getByRole('menuitemradio',{checked:true})).toHaveCount(1);
  await expect(page.locator('[data-field=from]')).toHaveAttribute('aria-checked','true');
  await page.locator('[data-field=to]').click();
  await page.locator('.multi-date').click();
  await page.locator('.multi-conditions input[type=date]').first().fill('2022-02-02');
  await box.press('Enter');
  expect(await page.evaluate(()=>window.lastQuery.criteria)).toMatchObject({to:'Recovery',dateMin:expect.any(Number)});
  await page.locator('[data-kind=attachments]').click();
  await expect(count).toHaveText('1 / 2');
  await box.fill('file');
  await page.locator('.multi-reset').click();
  await page.locator('[data-kind=mail]').click();
  await expect(field).toHaveAttribute('data-current','to');
  await expect(box).toHaveValue('Recovery');
  await expect(page.locator('.multi-date')).toContainText('2022-02-02');
  await page.locator('.multi-reset').click();
  await expect(box).toHaveValue('');
  await box.fill('Recovery');
  await expect(field).toHaveAttribute('data-current','any');
  await box.press('Enter');
  expect(await page.evaluate(()=>window.lastQuery.criteria)).toBeUndefined();
  await expect(page.locator('.hit')).toHaveCount(1);
  expect(await page.evaluate(()=>window.lastQuery.scope)).toEqual(['2']);
  const headers=page.locator('.multi-table th'),separators=headers.getByRole('separator');
  await expect(separators).toHaveCount(4);
  expect(await headers.evaluateAll(cells=>cells.map(c=>c.dataset.column))).toEqual(['title','folder','date','source']);
  await expect(page.locator('tbody td:last-child')).toContainText('same.pst');
  async function checkAutoFit(){
    await page.setViewportSize({width:1600,height:800});
    const title=page.locator('.multi-table th[data-column=title]');
    await expect.poll(async()=> (await title.boundingBox()).width).toBeGreaterThan(800);
    const before=await title.boundingBox();
    await page.setViewportSize({width:1800,height:800});
    await expect.poll(async()=> (await title.boundingBox()).width).toBe(before.width+200);
    await page.setViewportSize({width:480,height:600});
    await expect.poll(async()=> (await title.boundingBox()).width).toBeLessThan(480);
    await expect.poll(()=>page.locator('.multi-table').evaluate(el=>
      [...el.querySelectorAll('th span,.folder span,.source-label,.result-date span')].filter(n=>n.scrollWidth>n.clientWidth)
        .slice(0,3).map(n=>[n.textContent,n.scrollWidth,n.clientWidth]))).toEqual([]);
  }
  await checkAutoFit();
  for(const grip of await separators.all()){
    const width=Number(await grip.getAttribute('aria-valuenow'));
    await grip.press('ArrowRight');
    await expect(grip).toHaveAttribute('aria-valuenow',String(width+16));
  }
  const mailWidths=await page.evaluate(()=>window.layouts.mail);
  expect(Object.keys(mailWidths)).toEqual(['title','folder','date','source']);
  await page.locator('tbody td:last-of-type').first().waitFor();
  await page.locator('tbody button:not(.hit)').press('Enter');
  await expect(page.locator('.multi-summary')).toContainText(workspaceText('en','changed'));
  await box.press('Enter');
  await expect(page.locator('.multi-summary .issue')).toHaveCount(0);
  await second.uncheck();
  await expect(page.locator('.multi-summary strong span')).toHaveText('0');
  await expect(page.locator('.hit')).toHaveCount(0);
  await second.check();
  await expect(page.locator('.hit')).toHaveCount(1);
  await expect(page.locator('.multi-summary .issue')).toHaveCount(0);
  expect(await page.evaluate(()=>window.lastQuery.folders)).toEqual({'2':'9007199254740992'});
  for(const lang of languages){
    await page.evaluate(lang=>window.show(lang),lang);
    const view=page.getByRole('main',{name:workspaceText(lang,'workspace')});
    await expect(view).toBeVisible();
    await expect(view.locator('.multi-query')).toHaveValue('Recovery');
    await expect(view.locator('tbody')).toContainText('same.pst · #2');
    expect(await view.evaluate(el=>el.scrollWidth<=el.clientWidth&&el.querySelector('.multi-table').clientHeight>0)).toBe(true);
  }
  await page.locator('.hit').press('Enter');
  expect(await page.evaluate(()=>window.hit)).toMatchObject({source:'2',action:'preview',ref:'9007199254740992'});
  await page.locator('[data-kind=attachments]').click();
  await expect(page.locator('.hit')).toHaveCount(0);
  await page.locator('[data-kind=mail]').click();
  await expect(box).toHaveValue('Recovery');
  await page.locator('[data-kind=attachments]').click();
  await box.fill('other');
  await page.locator('button.multi-saved').click();
  await page.locator('[data-field="#合同"]').click();
  await expect(box).toHaveValue('合同*');
  expect(await page.evaluate(()=>window.lastQuery)).toMatchObject({kind:'attachments',scope:['2'],
    folders:{'2':'9007199254740992'},filter:{name:'合同*',types:['pdf']}});
  await expect(page.locator('.multi-summary .issue')).toHaveCount(0);
  await page.locator('.multi-add-field').click();
  await page.locator('[data-field=subject]').click();
  await subject.locator('input').fill('发票');
  await subject.locator('input').press('Enter');
  expect(await page.evaluate(()=>window.lastQuery.filter.subject)).toBe('');
  await expect(subject.locator('.condition-value')).toContainText('发票');
  await box.press('Enter');
  expect(await page.evaluate(()=>window.lastQuery.filter.subject)).toBe('发票');
  await expect(page.locator('.multi thead input')).toBeEnabled();
  expect((await page.locator('.multi thead input').boundingBox()).width).toBeGreaterThanOrEqual(14);
  expect(await page.evaluate(()=>window.lastQuery.filter.types)).toEqual(['pdf']);
  await page.evaluate(()=>window.hit=null);
  await page.locator('.hit').press('Enter');
  expect(await page.evaluate(()=>window.hit)).toMatchObject({source:'2',action:'preview'});
  await page.locator('.original').press('Enter');
  expect(await page.evaluate(()=>window.hit)).toMatchObject({source:'2',action:'original'});
  await first.press('Space');
  await expect(page.locator('.multi thead input')).toBeDisabled();
  await expect(count).toHaveText('2 / 2');
  await first.uncheck();
  await page.locator('.multi-reset').click();
  await expect(page.locator('.multi-summary')).toHaveCount(0);
  await expect(page.locator('.multi-table table')).toHaveCount(0);
  await expect(count).toHaveText('1 / 2');
  await page.evaluate(()=>window.perSource=10000);
  await page.locator('[data-ws=search]').click();
  const scroll=page.locator('.multi-table'),rows=scroll.locator('tbody tr');
  await expect(rows).toHaveCount(100);
  await expect(separators).toHaveCount(4);
  await checkAutoFit();
  const folderHead=scroll.locator('th[data-column=folder]'),narrow=(await folderHead.boundingBox()).width;
  await scroll.evaluate(el=>el.scrollTop=150*88);
  const longFolder=scroll.locator('tr[aria-rowindex="152"] .folder span');
  await expect(longFolder).toHaveText('客户订单与年度财务报表归档');
  await expect.poll(async()=> (await folderHead.boundingBox()).width).toBeGreaterThan(narrow);
  expect(await longFolder.evaluate(el=>el.scrollWidth<=el.clientWidth)).toBe(true);
  const wide=(await folderHead.boundingBox()).width;
  await scroll.evaluate(el=>el.scrollTop=0);
  await expect(rows.first()).toHaveAttribute('aria-rowindex','2');
  expect((await folderHead.boundingBox()).width).toBe(wide);
  const sourceWidth=Number(await separators.last().getAttribute('aria-valuenow'));
  await separators.last().press('ArrowRight');
  expect(await page.evaluate(()=>window.layouts.mail)).toEqual(mailWidths);
  expect(await page.evaluate(()=>window.layouts.attachments.source)).toBe(sourceWidth+16);
  for(const index of [80,160,240,4000,9999,90,0]){
    await scroll.evaluate((el,i)=>el.scrollTop=i*88,index);
    await expect(scroll.locator('tr[aria-rowindex="'+(index+2)+'"]')).toBeInViewport();
    await expect(rows).toHaveCount(100);
  }
  await page.evaluate(()=>window.perSource=1000000);
  await page.locator('[data-ws=search]').click();
  await expect(scroll.locator('table')).toHaveAttribute('aria-rowcount','1000001');
  await scroll.evaluate(el=>el.scrollTop=el.scrollHeight);
  await expect(rows.last()).toHaveAttribute('aria-rowindex','1000001');
  await expect(rows.last()).toBeInViewport();
  await scroll.evaluate(el=>el.scrollTop=0);
  await expect(rows.first()).toHaveAttribute('aria-rowindex','2');
  await expect(rows.first()).toBeInViewport();
  await page.evaluate(()=>{window.show('zh-Hans');window.beginSave();});
  await expect(page.locator('.multi-summary')).toContainText('正在保存附件…');
  await expect(page.locator('.multi-search')).toContainText('取消保存');
  await page.evaluate(()=>{window.saving={...window.saving,busy:false,saving:false};});
  await expect(page.locator('.multi-search')).not.toContainText('取消保存');
  await page.locator('.multi-reset').click();
  await expect(rows).toHaveCount(0);
  await page.locator('[data-ws=add]').click();
  await expect(count).toHaveText('1 / 3');
  await expect(second).toBeChecked();
  await expect(page.locator('aside input').last()).not.toBeChecked();
  expect(await page.evaluate(()=>window.extend)).toBe(false);
  const third=page.locator('aside input').last();
  await first.check();
  await expect(count).toHaveText('2 / 3');
  await expect(third).toBeEnabled();
  await third.check();
  await expect(count).toHaveText('3 / 3');
});
