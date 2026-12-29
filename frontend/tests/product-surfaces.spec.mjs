import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {fileURLToPath} from 'node:url';
import {join} from 'node:path';
import {mkdir,readFile} from 'node:fs/promises';

test('OpenMailStudio starts without a paywall and shows GPLv3 only, with no converter links',async({page,context})=>{
  const base='https://workspace.openmailstudio.invalid/';
  const assets=process.env.OPENMAILSTUDIO_UI_ASSETS;
  const bundle=assets?null:await build({absWorkingDir:fileURLToPath(new URL('../',import.meta.url)),entryPoints:['src/Desktop.jsx'],
    outdir:'test-assets',bundle:true,write:false,jsx:'automatic',format:'iife',define:{__OPENMAILSTUDIO_VERSION__:'"UI test"'},loader:{'.png':'dataurl'}});
  const contents=ext=>assets?readFile(join(assets,'workspace.'+ext),'utf8'):
    bundle.outputFiles.find(x=>x.path.endsWith('.'+ext)).text;
  await context.route(base+'**',route=>route.fulfill({contentType:'text/html',
    body:'<!doctype html><meta charset="utf-8"><div id="root"></div>'}));
  await page.addInitScript(()=>{
    Object.defineProperty(navigator,'languages',{value:['zh-CN']});
    const listeners=[];
    const recentFiles=n=>Array.from({length:n},(_,i)=>({id:i+1,name:'Archive '+i+'.pst',path:'D:/Archives/Archive '+i+'.pst'}));
    let revision=1,pendingCheck,compatibility=false;
    window.changeRecent=n=>listeners.forEach(cb=>cb({data:{id:0,status:'recent',data:{revision:++revision,files:recentFiles(n)}}}));
    window.chrome={webview:{addEventListener:(_,cb)=>listeners.push(cb),postMessage:m=>{
      if(m.op==='pick'&&window.cancelPicker){
        window.picks=(window.picks||0)+1;
        queueMicrotask(()=>listeners.forEach(cb=>cb({data:{id:m.id,status:'dismissed'}})));
        return;
      }
      if(m.op==='check_pst'){
        pendingCheck=m.id;
        window.finishCheck=(status,data)=>listeners.forEach(cb=>cb({data:{id:pendingCheck,session:0,status,data}}));
        window.finishCheck('progress',{phase:'references'});return;
      }
      if(m.op==='cancel_pst_check')window.finishCheck('canceled',{code:'browse.canceled'});
      if(m.op==='convert_compatibility')compatibility=!compatibility&&window.confirmMode===true;
      if(/^(store_|usage_|license_refresh)/.test(m.op))window.billing=true;
      if(m.op.startsWith('resource_'))window.resourceRequest=m.op;
      const data=['convert_info','convert_compatibility'].includes(m.op)?
        {lang:'zh-Hans',phase:'conversion',source:'sample.ost',outlook_compatibility:compatibility}:
        m.op==='pick'?{name:'test.pst',source_kind:'pst',folders:0}:m.op==='folders'?{folders:[],total:0}:
        m.op==='recent_list'?{revision:1,files:recentFiles(10)}:{};
      queueMicrotask(()=>listeners.forEach(cb=>cb({data:{id:m.id,status:'ok',session:0,data}})));
    }}};
  });
  async function shot(name){
    if(process.env.OPENMAILSTUDIO_UI_SHOTS){await mkdir(process.env.OPENMAILSTUDIO_UI_SHOTS,{recursive:true});await page.screenshot({path:join(process.env.OPENMAILSTUDIO_UI_SHOTS,name+'.png')});}
  }
  async function surface(name){
    await page.goto(base+name);
    await page.addStyleTag({content:await contents('css')});
    await page.addScriptTag({content:await contents('js')});
  }
  await surface('index.html');
  const frame=page.locator('.desktop > .app-frame');
  const expectFullHeight=async()=>{
    await expect(frame).toBeVisible();
    await expect(page.locator('.desktop > footer')).toHaveCount(0);
    await expect.poll(()=>frame.evaluate(el=>Math.abs(innerHeight-el.getBoundingClientRect().bottom))).toBeLessThan(1);
  };
  await expectFullHeight();
  expect(await page.evaluate(()=>window.resourceRequest)).toBeUndefined();
  const clip=page.locator('[data-module=center]');
  const clipTip=page.getByText('附件中心',{exact:true});
  await clip.hover();
  await expect(clipTip).toBeVisible();
  const clipBox=await clip.boundingBox();
  await expect.poll(async()=>(await clipTip.boundingBox())?.x).toBeGreaterThanOrEqual(clipBox.x+clipBox.width);
  await page.mouse.move(360,200);
  await expect(clipTip).toBeHidden();
  await page.locator('[data-module=calendar]').focus();
  await page.keyboard.press('Tab');
  await expect(clip).toBeFocused();
  await expect(clipTip).toBeVisible();
  await page.keyboard.press('Escape');
  await expect(clipTip).toBeHidden();
  const language=page.locator('.rail-preferences [aria-haspopup=menu]');
  const about=page.locator('.about-trigger');
  const railTip=page.getByRole('tooltip');
  for(const button of [page.locator('[data-workspace=enter]'),page.locator('[data-module=mcp]'),language,about]){
    const label=await button.getAttribute('aria-label');
    expect(label).toBeTruthy();
    expect(await button.getAttribute('title')).toBeNull();
    await button.hover();
    await expect(railTip).toHaveText(label);
    const rect=await button.boundingBox();
    await expect.poll(async()=>(await railTip.boundingBox())?.x).toBeGreaterThanOrEqual(rect.x+rect.width);
    await page.mouse.move(360,200);
    await expect(railTip).toBeHidden();
    await page.keyboard.press('Tab');
    await expect(button).toBeFocused();
    await expect(railTip).toHaveText(label);
    await page.keyboard.press('Escape');
    await expect(railTip).toBeHidden();
  }
  await language.click();
  await expect(page.getByRole('menuitemradio')).toHaveCount(10);
  await page.keyboard.press('Escape');
  await expect(language).toBeFocused();
  await page.evaluate(()=>window.cancelPicker=true);
  const start=page.locator('.module-start');
  for(const [i,key] of ['mail','people','calendar','center'].entries()){
    const tab=page.locator('[data-module='+key+']');
    await expect(tab).toBeEnabled();
    await tab.click();
    await expect(tab).toHaveAttribute('aria-pressed','true');
    await expect(start.locator('h2')).toHaveText(await tab.getAttribute('aria-label'));
    await expect(start.locator('.multi-art')).toBeVisible();
    await expect(start).toContainText('OST 或 PST');
    await expect(start).not.toContainText('添加邮箱');
    const load=start.getByRole('button',{name:'加载数据文件'});
    await load.click();
    await expect.poll(()=>page.evaluate(()=>window.picks)).toBe(i+1);
    await expect(load).toBeEnabled();
    await shot('start-'+key);
  }
  await start.getByRole('button',{name:'返回首页'}).click();
  await page.evaluate(()=>window.cancelPicker=false);
  await expect(page.locator('[data-launch="conversion"]')).toHaveAccessibleName('OST 转 PST');
  await expect(page.locator('[data-launch="pst_recovery"]')).toHaveAccessibleName('PST / OST 恢复');
  await expect(page.getByRole('button',{name:'永久解锁'})).toHaveCount(0);
  expect(await page.evaluate(()=>!!window.billing)).toBe(false);
  await expect(page.locator('.launch-actions button')).toHaveCount(6);
  const recent=page.locator('.recent-files ul'),viewport=page.viewportSize();
  await expect(recent.getByRole('button')).toHaveCount(10);
  const homePositions=()=>page.evaluate(()=>Object.fromEntries(
    ['.launch-mark','#open-status','.launch-actions','.recent-files header'].map(s=>[s,document.querySelector(s).getBoundingClientRect().top])));
  const anchors=await homePositions(),bottom=()=>page.locator('.recent-files').evaluate(el=>el.getBoundingClientRect().bottom);
  let shortBottom;
  for(const count of [0,1,5,10]){
    await page.evaluate(n=>window.changeRecent(n),count);
    await expect(page.locator('.recent-files li')).toHaveCount(count);
    expect(await homePositions()).toEqual(anchors);
    if(count===1)shortBottom=await bottom();
    if(count===5)expect(await bottom()).toBeGreaterThan(shortBottom);
  }
  await page.getByRole('button',{name:'清空记录',exact:true}).click();
  const cancel=page.getByRole('dialog').getByRole('button',{name:'取消',exact:true});
  await expect(cancel).toBeFocused();await cancel.click();
  await expect(page.getByRole('dialog')).toHaveCount(0);await expect(recent.getByRole('button')).toHaveCount(10);
  for(const [width,height,fits] of [[1166,728,true],[1024,490,false],[560,1000,true],[560,620,false],[1360,840,true]]){
    await page.setViewportSize({width,height});
    await expectFullHeight();
    const size=await recent.evaluate(el=>({content:el.scrollHeight,visible:el.clientHeight,
      top:el.parentElement.getBoundingClientRect().top,bottom:el.parentElement.getBoundingClientRect().bottom}));
    expect(size.content<=size.visible,`all ten entries visible at ${width}×${height}`).toBe(fits);
    expect(size.top).toBeGreaterThanOrEqual(0);
    expect(size.bottom).toBeLessThanOrEqual(height+1);
    if(!fits){
      await recent.getByRole('button').nth(8).focus();await page.keyboard.press('Tab');
      await expect(recent.getByRole('button').last()).toBeFocused();
      await expect(recent.getByRole('button').last()).toBeInViewport({ratio:1});
    }
  }
  await page.setViewportSize(viewport);
  await page.getByRole('button',{name:'关于 OpenMailStudio'}).click();
  const link=page.getByRole('dialog',{name:'关于 OpenMailStudio'}).getByRole('link',{name:/转换引擎源码/});
  await expect(page.getByRole('dialog',{name:'关于 OpenMailStudio'})).toBeVisible();
  await expect(page.getByText('GPL-3.0-only',{exact:true})).toHaveCount(0);
  await expect(page.locator('.licensePill')).toHaveText('开源许可');
  await expect(page.locator('.giving .ways button')).toHaveCount(2);
  const expectedVersion=assets?JSON.parse(await readFile(new URL('../package.json',import.meta.url),'utf8')).version:'UI test';
  await expect(page.locator('.about-version bdi')).toHaveText(expectedVersion);
  await expect(link).toHaveCount(0);await shot('about');
  await page.getByRole('dialog',{name:'关于 OpenMailStudio'}).getByRole('button',{name:'关闭',exact:true}).click();
  await expect(about).toBeFocused();
  await expect(page.locator('.launch-actions')).not.toContainText('免费');
  await expect(page.locator('[data-launch="conversion"]')).toHaveAccessibleName('OST 转 PST');
  await expect(page.locator('[data-launch="pst_recovery"]')).toHaveAccessibleName('PST / OST 恢复');
  await shot('full-start');
  await expect(page.locator('.launch-actions button')).toHaveCount(6);
  await expect(page.locator('[data-launch=workspace]')).toHaveAccessibleName('多邮箱工作区');
  await expect(page.locator('[data-launch=workspace]')).toHaveAccessibleDescription('跨 OST 和 PST 文件搜索邮件和附件');
  const advanced=page.locator('[data-launch=archive]');
  await expect(advanced).toHaveAccessibleName('PST 高级工具');
  for(const width of [1600,1200,880,760,560,480]){
    await page.setViewportSize({width,height:750});
    const cards=await page.locator('.launch-actions button').evaluateAll(rows=>rows.map(el=>el.getBoundingClientRect().toJSON()));
    const columns=width>=1200?6:width>=760?3:2;
    expect(cards.every(card=>card.right<=width&&Math.abs(card.width-cards[0].width)<1)).toBe(true);
    expect(cards.filter(card=>card.top===cards[0].top)).toHaveLength(columns);
  }
  await page.setViewportSize(viewport);
  await advanced.click();
  await expect(page.getByRole('dialog',{name:'PST 高级工具'})).toBeVisible();
  await shot('pst-split');
  await page.keyboard.press('Escape');
  await expect(advanced).toBeFocused();
  await page.locator('.launch-actions [data-launch]').first().click();
  await expect(page.locator('.mailbox-name small')).toHaveText('PST · 只读');
  await expectFullHeight();
  await expect(clip).toBeDisabled();
  await clip.hover();
  await expect(clipTip).toBeVisible();
  await page.mouse.move(360,200);
  await expect(clipTip).toBeHidden();
  const check=page.getByRole('dialog',{name:'检查 PST'});
  for(const status of ['canceled','busy','io','error','ok']){
    await page.locator('.mailbox-menu').click();
    await page.getByRole('menuitem',{name:'检查 PST'}).click();
    await expect(check.getByRole('status')).toHaveText('正在核对引用和表行…');
    if(status==='canceled'){
      await page.keyboard.press('Escape');
      await expect(check.getByRole('status')).toHaveText('检查已取消。');
    }else if(status==='busy'||status==='io'){
      await page.evaluate(code=>window.finishCheck('error',{code,kind:'io'}),status);
      await expect(check.getByRole('status')).toHaveText(status==='busy'?'当前任务尚未完成，请稍后重试检查。':'无法读取 PST 文件。请检查文件是否已移动或更改，再重新打开。');
    }else{
      await page.evaluate(s=>window.finishCheck(s,s==='ok'?{clean:true}:{code:'TC.row_id',kind:'bad-field',offset:512}),status);
      if(status==='error')await expect(check.locator('code')).toHaveText('TC.row_id · 0x200');
      else await expect(check.getByRole('status')).toHaveText('未发现 PST 结构异常。');
      await shot('check-'+status);
    }
    await check.getByRole('button',{name:'关闭'}).click();
    await expect(check).toHaveCount(0);
  }
  await surface('convert.html');await page.setViewportSize({width:720,height:580});
  await expect(page.locator('.convert-page header')).toBeVisible();
  await expect(page.locator('a,[role=link]')).toHaveCount(0);
  const mode=page.getByRole('checkbox',{name:'Outlook 兼容模式（实验性）'});
  await expect(mode).not.toBeChecked();
  await expect(mode).toHaveAccessibleDescription(/SCANPST/);
  await mode.click();await expect(mode).not.toBeChecked();
  await page.evaluate(()=>{window.confirmMode=true;});
  await mode.click();await expect(mode).toBeChecked();
  await mode.click();await expect(mode).not.toBeChecked();
});
