import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {readFile} from 'node:fs/promises';
const root=new URL('../',import.meta.url);
import {centerStrings} from '../src/centerStrings.mjs';
import {languages,translate} from '../src/locale.mjs';
test('search help uses a local contract example in every language',()=>{
  const words=['contract','合同','合約','契約書','contrat','contratto','contrato','Vertrag','계약서','contrato'];
  expect(centerStrings.wordExample).toEqual(words);
  words.forEach((word,i)=>{
    expect(centerStrings.contains[i]).toContain(word+'.pdf');
    expect(centerStrings.star[i]).toContain(word+'-2026.pdf');
    expect(centerStrings.andExample[i].split(' ')).toEqual([word,expect.any(String),'*.pdf']);
  });
});
test('every attachment center string is present in ten languages',()=>{
  languages.forEach((lang,i)=>{
    const t=translate(lang);
    expect(centerStrings.apply[i]).toBe(t('search_button'));
    expect(centerStrings.saveHelp[i]).toContain(t('search_button'));
  });
  for(const [key,values] of Object.entries(centerStrings)){
    expect(values,key).toHaveLength(10);
    expect(values.every(x=>x.trim()),key).toBeTruthy();
  }
});
async function mountCenter(page,context,pageSize=64){
  await context.setOffline(true);
  const bundle=await build({stdin:{contents:`
    import {createRoot} from 'react-dom/client';
    import {AttachmentCenter} from './src/AttachmentCenter.jsx';
    import {translate} from './src/locale.mjs';
    const root=createRoot(document.getElementById('root'));
    window.show=(lang,active=true,session=2)=>root.render(<AttachmentCenter key={session} file={{session,name:"Synthetic"}} active={active}
      lang={lang} t={translate(lang)}/>);
    show("zh-Hans");`,resolveDir:process.cwd(),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.setContent('<div id="root" style="height:100vh;display:flex;flex-direction:column"></div>');
  for(const name of ['workspace','desktop','center','controls'])await page.addStyleTag({content:await readFile(new URL('src/'+name+'.css',root),'utf8')});
  await page.evaluate(pageSize=>{
    let listener,types=[],selected=0,selectedKey=1,presets=[{label:'@existing',extensions:'pdf'}];
    window.calls=[];
    window.chrome.webview={addEventListener(_,cb){listener=cb},postMessage({id,op,args,name,preset,view,widths}){
      let data={folders:[],presets:[],total:0};
      if(window.failControls&&(op==='folders'||op==='column_layout'&&widths)){
        queueMicrotask(()=>listener({data:{id,status:'error',data:{code:'internal.failure'}}}));
        return;
      }
      if(op==='column_layout'&&view==='center'){
        if(widths)window.centerWidths=widths;
        data=window.centerWidths||{};
      }
      if(op==='folders')data={total:5,folders:[
        {nid:1,name:'',mail_visible:false},{nid:2,name:'IPM_SUBTREE',mail_visible:false},
        {nid:3,name:'客户',normal:1,mail_visible:true},{nid:4,parent:3,name:'订单',normal:2,mail_visible:true},
        {nid:5,name:'   ',mail_visible:true}]};
      if(op.startsWith('center_preset_')){
        if(name)presets=presets.filter(p=>p.label!==name);
        if(preset)presets.push({label:name,...preset});
        data.presets=presets;
      }
      if(op==='center'){
        calls.push(args);if(args.filter)types=args.filter.types;
        if(args.action==='page'&&window.failNextPage){
          window.failNextPage=false;
          queueMicrotask(()=>listener({data:{id,status:'error',data:{code:'center.read'}}}));
          return;
        }
        if(['begin','advance','stop'].includes(args.action)){
          const reply=window.batchReplies.shift();
          queueMicrotask(()=>listener({data:reply?{id,status:'ok',data:{batch:23,...reply}}:
            {id,status:'error',data:{code:'internal.failure'}}}));
          return;
        }
        if(args.filter?.name==='x'.repeat(257)){
          queueMicrotask(()=>listener({data:{id,status:'error',data:{code:'center.filter'}}}));
          return;
        }
        if(args.action==='open'){
          if(window.failOpen){
            queueMicrotask(()=>listener({data:{id,status:'error',data:{code:'center.read'}}}));
            return;
          }
          window.finishOpen=()=>listener({data:{id,status:'ok',data:{}}});
          return;
        }
        const matches=args.filter?.name==='large'||window.large?500000:types.length===1?75:150;
        if(matches===500000)window.large=true;
        if(args.mode==='all')selected=matches;
        if(args.mode==='toggle'){selected=1;selectedKey=args.key;}
        if(args.mode==='range')selected=Math.abs(args.key-args.anchor)+1;
        const offset=args.offset||0;
        if(args.action==='start')window.job=id;
        if(['start','query','sort'].includes(args.action))window.revision=id;
        data={state:window.scanState||'complete',scanned:150,found:150,counts:{pdf:75,excel:75,all:150},matches,revision:window.revision,job:window.job,offset,selected,supported:selected,
          rows:Array.from({length:Math.min(matches-offset,pageSize)},(_,i)=>({key:offset+i+1,name:'合同'+(offset+i+1)+'.pdf',sender:'显示名称',address:i?'':'abc@example.invalid',type:'pdf',supported:true}))};
        if(args.filter?.custom?.['@existing'])data.counts['@existing']=75;
        for(const r of data.rows){
          r.subject='客户的原始邮件主题'.repeat(8);
          r.selected=selected===1?r.key===selectedKey:r.key<=selected;
        }
        data.rows[0].subjectName='客户的原始邮件主题_合同1.pdf';
        if(!offset&&window.replacementName)data.rows[0].name=window.replacementName;
        if(!offset)Object.assign(data.rows[5],{issue:'oversize',oversize:true,supported:false});
        data.sample=data.rows[0];data.single=selected===1?1:0;
      }
      queueMicrotask(()=>listener({data:{id,status:'ok',data}}));
    }};
  },pageSize);
  await page.addScriptTag({content:bundle.outputFiles[0].text});
}

async function exportList(page,context,replies){
  await mountCenter(page,context);
  await page.evaluate(items=>window.batchReplies=items,replies);
  const grid=page.locator('.ac-list');
  await expect(grid).toHaveAttribute('aria-rowcount','150');
  await grid.press('Control+a');
  await page.locator('.ac-more button').first().click();
  await page.locator('.ac-csv').click();
  await page.locator('.ac-confirm').click();
  await expect(page.locator('.ac-options')).toHaveCount(0);
}

test('a batch cancelled during begin shows the final counters without advancing',async({page,context})=>{
  await exportList(page,context,[{finished:true,remaining:150}]);
  const report=page.locator('.ac-report');
  await expect(report).toContainText('已取消');
  await expect(report).toContainText('未处理 150');
  expect(await page.evaluate(()=>calls.slice(calls.findIndex(x=>x.action==='begin')).map(x=>x.action))).toEqual(['begin','page']);
});

test('lost CSV progress and stop replies never display provisional rows as a final report',async({page,context})=>{
  await exportList(page,context,[{finished:false,remaining:150},{finished:false,checked:12,remaining:138},null,null]);
  await expect(page.locator('.ac-alert')).toContainText('无法保存附件');
  await expect(page.locator('.ac-report')).toHaveCount(0);
  expect(await page.evaluate(()=>calls.filter(x=>x.action==='stop').length)).toBe(1);
});

test('attachment paging reaches both ends when the byte budget shortens a page',async({page,context})=>{
  await mountCenter(page,context,24);
  const grid=page.locator('.ac-list');
  await expect(grid).toHaveAttribute('aria-rowcount','150');
  await grid.press('End');
  const last=page.getByText('合同150.pdf',{exact:true});
  await expect(last).toBeInViewport();
  await last.click({modifiers:['Control']});
  await expect(grid.getByRole('checkbox',{name:'合同150.pdf'})).toBeChecked();
  await grid.press('Home');
  await expect(page.getByText('合同1.pdf',{exact:true})).toBeInViewport();
  await grid.press('End');
  await expect(last).toBeInViewport();
  await expect.poll(()=>page.evaluate(()=>calls.filter(x=>x.action==='page').length)).toBeLessThanOrEqual(5);
});

test('growing the viewport past one page keeps the entire visible range selectable',async({page,context})=>{
  await page.setViewportSize({width:1280,height:560});
  await mountCenter(page,context,12);
  const grid=page.locator('.ac-list');
  await expect(grid).toHaveAttribute('aria-rowcount','150');
  await page.setViewportSize({width:1280,height:1280});
  await expect(page.getByText('合同25.pdf',{exact:true})).toBeInViewport();
  await grid.press('End');
  const last=grid.getByRole('checkbox',{name:'合同150.pdf'});
  await expect(last).toBeInViewport();
  await last.check();
  await expect(last).toBeChecked();
  await expect(page.getByText('合同126.pdf',{exact:true})).toBeInViewport();
  await grid.press('Home');
  await expect(page.getByText('合同1.pdf',{exact:true})).toBeInViewport();
  await expect(page.getByText('合同25.pdf',{exact:true})).toBeInViewport();
  expect(await grid.getByRole('row').count()).toBeLessThan(50);
});

test('a rescan does not carry an open error over to a reused attachment key',async({page,context})=>{
  await mountCenter(page,context);
  await page.evaluate(()=>{window.failOpen=true;window.scanState='partial';});
  const row=page.locator('.ac-row:not(.ac-head)').first();
  await row.locator('b').dblclick();
  await expect(row).toHaveAttribute('data-issue','openFailed');
  await page.keyboard.press('Escape');
  await page.locator('.ac-head [data-column=subject]').click();
  await expect(page.locator('.ac-progress button')).toBeVisible();
  await page.evaluate(()=>{window.replacementName='新文件.pdf';window.scanState='complete';});
  await page.locator('.ac-progress button').click();
  await expect(row).toContainText('新文件.pdf');
  await expect(row).not.toHaveAttribute('data-issue','openFailed');
});

test('a failed page read after selecting all preserves the acknowledged selection',async({page,context})=>{
  await page.setViewportSize({width:1280,height:1280});
  await mountCenter(page,context,12);
  const grid=page.locator('.ac-list');
  await expect(page.getByText('合同25.pdf',{exact:true})).toBeInViewport();
  await page.evaluate(()=>window.failNextPage=true);
  await grid.press('Control+a');
  await expect(page.locator('.ac-alert')).toBeVisible();
  await expect(page.locator('.ac-summary')).toContainText('150');
  await expect(grid.getByRole('checkbox',{name:'合同25.pdf'})).toBeChecked();
  expect(await page.evaluate(()=>calls.filter(x=>x.action==='select').length)).toBe(1);
});

test('attachment center keeps scoped selections and matches combined formats',async({page,context})=>{
  await mountCenter(page,context);
  const row=page.locator('.ac-row:not(.ac-head)').first();
  const before=await page.locator('.ac-list').boundingBox();
  await expect(row).toContainText('abc@example.invalid');
  // Switching from Mail to Attachments must not change the workspace palette.
  const palette=()=>page.locator('.ac').evaluate(el=>{
    const style=getComputedStyle(el);
    return [style.backgroundColor,style.color,style.colorScheme,
      getComputedStyle(el.querySelector('.ac-search')).backgroundColor,
      getComputedStyle(el.querySelector('.ac-row[data-issue]')).color];
  });
  await page.emulateMedia({colorScheme:'light'});
  const light=await palette();
  expect(light[0]).toBe('rgb(255, 255, 255)');
  await page.emulateMedia({colorScheme:'dark'});
  expect(await palette()).toEqual(light);
  await expect(page.locator('[data-type="@existing"] small')).toHaveText('75');
  await expect(page.locator('.ac-bottom')).toContainText('打开原邮件');
  await expect(page.locator('.ac-list')).not.toContainText('显示名称');
  await expect(page.locator('.ac-list')).not.toContainText('可提取');
  await expect(page.locator('.ac-head')).not.toContainText('状态');
  await expect(page.locator('.ac-head')).toContainText('邮件主题');
  const title=row.locator('[data-column=subject]');
  await expect(title).toHaveCSS('text-overflow','ellipsis');
  const initial=(await title.boundingBox()).width;
  await page.locator('.ac-head [data-column=subject] .splitter').press('ArrowRight');
  expect(await page.evaluate(()=>Object.keys(window.centerWidths))).toHaveLength(7);
  expect((await title.boundingBox()).width).toBe(initial+16);
  await page.locator('.ac-row[data-issue=oversize] b').click();
  await expect(page.getByRole('dialog')).toContainText('150 MiB');
  await page.keyboard.press('Escape');
  await page.getByRole('button',{name:'筛选条件'}).click();
  await expect(page.locator('.ac-filters input[type=number]')).toHaveCount(0);
  await page.getByLabel('邮件主题包含').fill('报价');
  await expect.poll(()=>page.evaluate(()=>calls.filter(x=>x.action==='query').at(-1)?.filter.subject)).toBe('报价');
  const folder=page.getByRole('combobox',{name:'文件夹'});
  await folder.click();
  await expect(page.getByRole('option')).toHaveCount(3);
  await folder.fill('订');
  await expect(page.getByRole('option')).toHaveCount(1);
  await folder.press('Enter');
  await expect.poll(()=>page.evaluate(()=>calls.filter(x=>x.action==='query').at(-1)?.filter.folder)).toBe(4);
  await page.getByRole('button',{name:'筛选条件'}).click();
  await row.locator('b').dblclick();
  await page.waitForFunction(()=>!!window.finishOpen);
  await expect(page.locator('.ac-list')).toHaveAttribute('aria-busy','true');
  expect(await page.locator('.ac-list').boundingBox()).toEqual(before);
  await page.evaluate(()=>window.finishOpen());
  await expect(page.locator('.ac-list')).toHaveAttribute('aria-busy','false');
  await expect(page.locator('.ac [role=alert]')).toHaveCount(0);
  expect(await page.locator('.ac-list').boundingBox()).toEqual(before);
  await expect.poll(()=>page.evaluate(()=>calls.filter(x=>x.action==='open').length)).toBe(1);
  expect(await page.evaluate(()=>calls.filter(x=>x.action==='select'))).toHaveLength(0);
  const other=page.locator('.ac-row:not(.ac-head)').nth(4);
  const menuSave=page.locator('.ac-menu .ac-extract');
  await other.locator('b').click({button:'right'});
  await expect(menuSave).toHaveText('另存为…');
  await expect(other.getByRole('checkbox')).not.toBeChecked();
  await page.keyboard.press('Escape');
  expect(await page.evaluate(()=>calls.filter(x=>x.action==='select'))).toHaveLength(0);
  await row.getByRole('checkbox').click();
  await expect.poll(()=>page.evaluate(()=>calls.filter(x=>x.action==='select').length)).toBe(1);
  await expect(page.locator('.ac-bottom .ac-extract')).toHaveText('另存为…');
  await other.locator('b').click({button:'right'});
  await menuSave.click();
  await expect.poll(()=>page.evaluate(()=>calls.find(x=>x.action==='save_as')?.key)).toBe(5);
  await expect(row.getByRole('checkbox')).toBeChecked();
  await page.locator('.ac-row:not(.ac-head)').nth(3).getByRole('checkbox').click({modifiers:['Shift']});
  await expect.poll(()=>page.evaluate(()=>calls.filter(x=>x.action==='select').at(-1)?.anchor)).toBe(1);
  await expect(page.locator('.ac-bottom .ac-extract')).toHaveText('批量保存…');
  await expect(row).toHaveAttribute('aria-selected','true');
  await expect(row).toHaveCSS('background-color','rgba(0, 0, 0, 0)');
  await expect(row.getByRole('checkbox')).toBeChecked();
  await other.locator('b').click({button:'right'});
  await expect(menuSave).toHaveText('另存为…');
  await expect(page.locator('.ac-list [aria-selected=true]')).toHaveCount(4);
  await expect(other.getByRole('checkbox')).not.toBeChecked();
  await page.keyboard.press('Escape');
  await row.locator('b').click({button:'right'});
  await expect(menuSave).toHaveText('批量保存…');
  await page.keyboard.press('Escape');
  expect(await page.evaluate(()=>calls.filter(x=>x.action==='select'))).toHaveLength(2);
  await expect(row).toHaveAttribute('aria-selected','true');
  await expect(row.getByRole('checkbox')).toBeChecked();
  await page.locator('.ac-bottom .ac-extract').click();
  await expect(page.getByRole('dialog')).not.toContainText('{name}');
  await expect(page.getByRole('dialog')).toContainText('内容相同');
  const naming=page.locator('.ac-options').getByRole('combobox').last();
  await naming.click();
  await expect(page.getByRole('dialog').getByRole('option',{selected:true})).toHaveCount(1);
  await page.keyboard.press('Escape');
  await expect(naming).toBeVisible();
  await naming.click();
  await page.getByRole('option',{name:'邮件主题 + 文件名'}).click();
  await expect(page.locator('.ac-preview')).toContainText('客户的原始邮件主题_合同1.pdf');
  await page.keyboard.press('Escape');
  await expect(page.locator('.ac-bottom')).not.toContainText('查重');
  await page.locator('.ac-search').focus();
  await expect(page.locator('.ac-search')).toHaveCSS('outline-style','none');
  await expect(page.locator('.ac-search')).toHaveCSS('background-color','rgba(0, 0, 0, 0)');
  await page.locator('.ac-help').click();
  await expect(page.getByRole('dialog')).toContainText('合同*');
  await expect(page.getByRole('dialog')).toContainText('#+');
  await expect(page.getByRole('dialog')).toContainText('@+');
  await expect(page.getByRole('dialog')).toContainText('合同 采购 *.pdf');
  await page.keyboard.press('Escape');
  await page.locator('.ac-saved').click();
  await expect(page.getByRole('dialog')).toContainText('以后在任意邮箱点击“搜索”即可使用');
  await page.keyboard.press('Escape');
  await page.locator('.ac-search').fill('合同*');
  await page.locator('.ac-search').press('Enter');
  const pdf=page.locator('[data-type=pdf]'),excel=page.locator('[data-type=excel]');
  await pdf.click();await expect(pdf).toHaveAttribute('aria-pressed','true');
  await excel.press('Space');await expect(excel).toHaveAttribute('aria-pressed','true');
  await expect(page.locator('.ac-list')).toHaveJSProperty('inert',false);
  await page.locator('.ac-list').press('Control+a');
  await expect(page.locator('.ac-summary')).toContainText('150');
  await page.locator('.ac-list').press('End');
  await expect(page.getByText('合同150.pdf',{exact:true})).toBeVisible();
  await page.evaluate(()=>show('de',false));await page.evaluate(()=>show('de'));
  await expect(page.locator('[data-type=ppt]')).toContainText('PowerPoint');
  await expect(pdf).toHaveAttribute('aria-pressed','true');
  expect(await page.evaluate(()=>calls.filter(x=>x.action==='start').length)).toBe(1);
  await excel.click();await pdf.click();
  await expect(page.locator('[data-type=all]')).toHaveAttribute('aria-pressed','true');
  await page.locator('.ac-search').clear();
  await page.locator('.ac-search').press('Enter');
  await expect.poll(()=>page.evaluate(()=>calls.filter(x=>x.action==='query').at(-1)?.filter?.name)).toBe('');
  await page.locator('.ac-tags button').last().click();
  await page.locator('input[placeholder="pdf, ofd, xml"]').fill('*.pdf');
  const edit=page.getByRole('dialog');
  await edit.locator('input').first().fill('invoice');
  await edit.locator('button[type=submit]').click();
  await expect(edit.getByRole('alert')).toBeVisible();
  await page.locator('input[placeholder="pdf, ofd, xml"]').fill('.PDF， pdf、 ofd； XML');
  await expect(page.locator('input[placeholder="pdf, ofd, xml"]')).toHaveValue('.PDF, pdf, ofd; XML');
  await edit.locator('button[type=submit]').click();
  await expect(edit.getByText('invoice',{exact:true})).toBeVisible();
  await page.keyboard.press('Escape');
  const invoice=page.locator('[data-type="@invoice"]');
  await expect(invoice).toHaveAttribute('data-hint','pdf ofd xml');
  await invoice.click();
  await page.locator('.ac-saved').click();
  await edit.locator('input').first().fill('remember');
  await edit.locator('button[type=submit]').click();
  await expect(edit.getByText('remember',{exact:true})).toBeVisible();
  await page.keyboard.press('Escape');
  await invoice.click();
  await expect(invoice).toHaveAttribute('aria-pressed','false');
  await page.evaluate(()=>show('en',true,3));
  await page.locator('.ac-saved').click();
  await edit.getByRole('button',{name:'Search',exact:true}).click();
  await expect(invoice).toHaveAttribute('aria-pressed','true');
  await expect.poll(()=>page.evaluate(()=>calls.filter(x=>x.action==='query').at(-1)?.filter.subject)).toBe('报价');
  await page.locator('.ac-saved').click();
  await edit.getByRole('button',{name:'Delete'}).click();
  await expect(edit.getByText('remember',{exact:true})).toHaveCount(0);
  await page.keyboard.press('Escape');
  await page.locator('.ac-search').fill('large');
  await page.locator('.ac-search').press('Enter');
  await expect(page.locator('.ac-list')).toHaveAttribute('aria-rowcount','500000');
  await page.locator('.ac-list').press('End');
  await expect(page.getByText('合同500000.pdf',{exact:true})).toBeInViewport();
  await page.locator('.ac-list').press('Control+a');
  await page.locator('.ac-search').fill('x'.repeat(257));
  await page.locator('.ac-search').press('Enter');
  await expect(page.locator('.ac-alert')).toBeVisible();
  await expect(page.locator('.ac-bottom .ac-extract')).toBeDisabled();
  await page.locator('.ac-search').fill('corrected');
  await page.locator('.ac-search').press('Enter');
  await expect.poll(()=>page.evaluate(()=>calls.filter(x=>x.action==='query').at(-1)?.filter.name)).toBe('corrected');
  await expect(page.locator('.ac-list')).not.toHaveAttribute('inert','');
  await page.locator('.ac-list').press('Control+a');
  await expect(page.locator('.ac-bottom .ac-extract')).toBeEnabled();
  await page.evaluate(()=>{window.failControls=true;show('zh-Hans',true,4);});
  await expect(page.locator('.ac-alert')).toContainText('无法读取文件夹列表，请重新打开邮箱。');
  await page.locator('.ac-head .splitter').first().press('ArrowRight');
  await expect(page.locator('.ac-alert')).toContainText('未能保存列宽设置。');
});
