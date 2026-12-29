import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {fileURLToPath} from 'node:url';
import {translate} from '../src/locale.mjs';
import {ROW} from '../src/mailWindow.mjs';

const t=translate('en');
async function openList(page,folderSize=123) {
  await page.setContent('<style>.desktop-list{height:260px;overflow:auto}.row-space{position:relative}.message-row{position:absolute}</style><div id="root"></div>');
  await page.evaluate(folderSize=>{
    const callbacks=[],mail=nid=>({nid,subject:'Message '+nid,sender:'Sender',state:'ok',body:'Preview',body_state:'plain',attachments:[],
      from_me:nid>=2&&nid<=4,item_kind:nid===4?'request':'',recipients:nid===3?'':'Alex Lee; Bob Chen'});
    let matches=0,token=0;
    window.chrome={webview:{addEventListener:(_,fn)=>callbacks.push(fn),postMessage:m=>{
      let data={};
      if(m.op==='pick')data={name:'Synthetic.pst',source_kind:'pst',folders:1,export_eml:true};
      if(m.op==='folders')data={total:1,folders:[{nid:7,name:'Inbox',normal:folderSize,mail_visible:true,inbox:true}]};
      if(m.op==='search'){
        matches=m.query==='none'?0:61;
        data={token:++token,scanned:123,matches,incomplete:47,finished:true};
      }
      if(m.op==='page'||m.op==='search_page'){
        const total=m.op==='search_page'?m.through:m.view.filter==='unread'?53:folderSize;
        data={offset:m.offset,total,items:Array.from({length:Math.min(m.count,total-m.offset)},(_,i)=>mail(1+m.offset+i))};
      }
      if(m.op==='item')data=mail(m.nid);
      queueMicrotask(()=>callbacks.forEach(fn=>fn({data:{session:1,id:m.id,status:'ok',data}})));
    }}};
  },folderSize);
  const bundle=await build({stdin:{contents:"import './src/Desktop.jsx';",resolveDir:fileURLToPath(new URL('../',import.meta.url))},
    bundle:true,write:false,jsx:'automatic',define:{__OPENMAILSTUDIO_VERSION__:'"test"'},loader:{'.css':'empty','.png':'dataurl'}});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  await page.getByRole('button',{name:t('openOst'),exact:true}).click();
}

test('moved outgoing mail shows recipients in the list and preserves the real sender in the reader',async({page})=>{
  await openList(page,4);
  const rows=page.locator('.desktop-list [role=option]');
  await expect(rows.first().locator('.row-top strong')).toHaveText('Sender');
  const sent=rows.nth(1);
  await expect(sent.locator('.row-top strong')).toHaveText('Alex Lee; Bob Chen');
  await expect(sent.locator('.avatar')).toHaveText('AL');
  await expect(sent.locator('small')).not.toContainText('Alex Lee');
  await expect(rows.nth(2).locator('.row-top strong')).toHaveText('—');
  await expect(rows.nth(3).locator('.row-top strong')).toHaveText('Alex Lee; Bob Chen');
  await expect(rows.nth(3).locator('small')).toContainText(t('request'));
  await sent.click();
  await expect(page.locator('.reading .byline .sender')).toContainText('Sender');
  const input=page.getByRole('combobox');
  await input.fill('Message');await input.press('Enter');
  await expect(page.locator('.list-search-status')).toBeVisible();
  await expect(rows.nth(1).locator('.row-top strong')).toHaveText('Alex Lee; Bob Chen');
});

test('a million rows remain reachable by scrollbar and End in WebView-sized CSS coordinates',async({page})=>{
  await openList(page,1000000);
  const list=page.locator('.desktop-list'),last=list.locator('[aria-posinset="1000000"]');
  await expect(list.getByRole('option').first()).toHaveAttribute('aria-setsize','1000000');
  await list.evaluate(el=>el.scrollTop=el.scrollHeight);
  await expect(last).toBeInViewport();
  await list.press('Home');
  await expect(list.locator('[aria-posinset="1"]')).toBeInViewport();
  await list.press('End');
  await expect(last).toBeInViewport();
  await expect(last).toHaveAttribute('data-active-row','true');
  await list.press('ArrowUp');
  await expect(list.locator('[aria-posinset="999999"]')).toHaveAttribute('data-active-row','true');
  await list.evaluate(el=>el.scrollTop=(el.scrollHeight-el.clientHeight)/2);
  await expect(list.locator('[aria-posinset="500000"]')).toBeInViewport();
  expect(await list.getByRole('option').count()).toBeLessThan(20);
});

test('batch export keeps the subject of a keyboard selection after scrolling its page out of cache',async({page})=>{
  await openList(page,300);
  const list=page.locator('.desktop-list');
  await expect(list.locator('#m-1')).toHaveAttribute('aria-selected','true');
  await list.press('ArrowDown');
  await expect(list.locator('#m-2')).toHaveAttribute('aria-selected','true');
  for(const index of [50,100,150,200,250]) {
    await list.evaluate((el,top)=>el.scrollTop=top,index*ROW);
    await expect(list.locator('#m-'+(index+1))).toBeInViewport();
  }
  const last=list.locator('#m-251');
  await last.click({modifiers:['Control']});
  await last.click({button:'right'});
  await page.evaluate(()=>{
    const wire=window.chrome.webview,send=wire.postMessage;
    window.entries=[];
    wire.postMessage=m=>{
      if(m.op==='batch_entry')window.entries.push([m.nid,m.subject]);
      send(m);
    };
  });
  await page.getByRole('menuitem',{name:t('batchMailAs',2,'EML'),exact:true}).click();
  await expect.poll(()=>page.evaluate(()=>window.entries.length)).toBe(2);
  expect(await page.evaluate(()=>window.entries)).toEqual([[2,'Message 2'],[251,'Message 251']]);
});

test('Ctrl+A selects the entire current folder, filter or result set and leaves text inputs alone',async({page})=>{
  await openList(page);
  const list=page.locator('.desktop-list'),rows=list.getByRole('option'),input=page.getByRole('combobox');
  async function checkAll(total){
    await expect(rows.first()).toHaveAttribute('aria-setsize',String(total));
    await rows.first().click();
    await list.press('Control+a');
    await expect(rows.nth(1)).toHaveAttribute('aria-selected','true');
    await list.evaluate(el=>el.scrollTop=el.scrollHeight);
    const last=list.locator('[aria-posinset="'+total+'"]');
    await expect(last).toHaveAttribute('aria-selected','true');
    await last.click({button:'right'});
    await expect(page.getByRole('menuitem',{name:t('batchMailAs',total,'EML'),exact:true})).toBeVisible();
    await page.keyboard.press('Escape');
    await last.click({modifiers:['Control']});
    await expect(last).toHaveAttribute('aria-selected','false');
    await list.evaluate(el=>el.scrollTop=0);
  }
  await checkAll(123);
  await page.getByRole('button',{name:t('listUnread'),exact:true}).click();
  await checkAll(53);
  await page.getByRole('button',{name:t('listAll'),exact:true}).click();
  await input.fill('match');await input.press('Control+a');
  expect(await input.evaluate(el=>el.value.substring(el.selectionStart,el.selectionEnd))).toBe('match');
  await input.press('Enter');
  await checkAll(61);
  await expect(page.locator('.list-search-status')).not.toContainText(t('search_partial',47));
  await input.fill('none');await input.press('Enter');
  await expect(list).toHaveText(t('search_no_matches'));
});
