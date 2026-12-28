// Opt-in only. Exercise the production React tree using synthetic bridge replies.
import assert from 'node:assert/strict';
import {setTimeout as delay} from 'node:timers/promises';
import {fileURLToPath} from 'node:url';
import {chromium} from '@playwright/test';
import {build} from 'esbuild';
import {translate} from '../src/locale.mjs';

const iterations = Number(process.argv[2] || 500);
const durationSeconds = Number(process.argv[3] || 0);
assert(Number.isSafeInteger(iterations) && iterations > 0);
assert(Number.isFinite(durationSeconds) && durationSeconds >= 0);
const bundle = await build({
  entryPoints:['src/Desktop.jsx'], absWorkingDir:fileURLToPath(new URL('../',import.meta.url)),
  write:false, bundle:true, outdir:'out', jsx:'automatic', minify:true, format:'iife',
  define:{__OPENMAILSTUDIO_VERSION__:'"test"', 'process.env.NODE_ENV':'"production"'},
  loader:{'.png':'dataurl'}
});
const browser = await chromium.launch({headless:true, channel:process.env.UI0_BROWSER_CHANNEL ||
  (process.platform === 'win32' ? 'msedge' : 'chromium')});
try {
  const page = await browser.newPage({locale:'en-US',viewport:{width:1360,height:840}});
  await page.context().setOffline(true);
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.setContent('<div id="root"></div>');
  await page.evaluate(() => {
    const listeners = new Set();
    let session = 0;
    const stats = window.stats = {opens:0, closes:0, previews:0, pages:0,
      get bridgeListeners() { return listeners.size; }};
    window.chrome ??= {};
    window.chrome.webview = {
      addEventListener(_,fn) { listeners.add(fn); },
      removeEventListener(_,fn) { listeners.delete(fn); },
      postMessage(m) {
        let data = {};
        if(m.op === 'pick') {
          session = ++stats.opens;
          data = {name:'Synthetic-' + session + '.pst', source_kind:'pst', folders:1};
        }
        if(m.op === 'folders')
          data = {total:1, folders:[{nid:7,name:'Inbox',normal:2000,mail_visible:true,inbox:true}]};
        if(m.op === 'page') {
          stats.pages++;
          data = {offset:m.offset,total:2000,
            items:Array.from({length:Math.min(m.count,2000-m.offset)}, (_,i) =>
              ({nid:1+i+m.offset,subject:'Synthetic row ' + session + '/' + (1+i+m.offset)}))};
        }
        if(m.op === 'item') {
          stats.previews++;
          const key = session + '-' + m.nid;
          data = {nid:m.nid,subject:key,sender:'Synthetic',state:'ok',body_state:'plain',
            body:(key + ' test body ').repeat(4096),attachments_state:'ok',
            attachments:[{nid:9, by_value:true, name:key + '.txt'}]};
        }
        if(m.op === 'close') stats.closes++;
        const message = {data:{id:m.id, status:'ok', session, data}};
        queueMicrotask(() => listeners.forEach(fn=>fn(message)));
      }
    };
  });
  for(const output of bundle.outputFiles) {
    if(output.path.endsWith('.css')) await page.addStyleTag({content:output.text});
    if(output.path.endsWith('.js')) await page.addScriptTag({content:output.text});
  }
  const cdp = await page.context().newCDPSession(page);
  await cdp.send('Performance.enable');
  const close = translate('en')('viewer_close_mailbox');
  let warm;
  const start = Date.now();
  for(let cycle = 1; cycle <= iterations; cycle++) {
    // Run the warm-up at full speed, then spread page switches across the soak.
    if(durationSeconds > 0 && cycle > Math.min(50, iterations - 1)) {
      const warmup = Math.min(50, iterations - 1);
      const due = start + durationSeconds * 1000 * (cycle - warmup) / (iterations - warmup);
      if(due > Date.now()) await delay(due - Date.now());
    }
    await page.evaluate(async ({cycle,close}) => {
      async function waitFor(find, label) {
        const until = performance.now() + 5000;
        for(;;) {
          const el = find();
          if(el) return el;
          if(performance.now() > until) throw Error(label + ': ' + document.body.innerText.slice(0,210));
          await new Promise(requestAnimationFrame);
        }
      }
      const home = () => document.querySelector('[data-launch=openOst]:enabled');
      (await waitFor(home,'home')).click();
      const attachment = n => () => document.body.innerText.includes(cycle + '-' + n + '.txt');
      await waitFor(attachment(1),'initial preview');
      (await waitFor(() => document.querySelector('#m-3'),'item')).click();
      await waitFor(attachment(3),'new preview');
      const list = document.querySelector('.desktop-list');
      list.scrollTop = list.scrollHeight;
      (await waitFor(() => list.querySelector('#m-2000'),'last page')).click();
      await waitFor(attachment(2000),'last preview');
      list.scrollTop = 0;
      await waitFor(() => list.querySelector('#m-1'),'first page');
      document.querySelector('.mailbox-menu').click();
      const menu = () => Array.from(document.querySelectorAll('[role=menuitem]'))
        .find(el=>el.textContent.trim() === close);
      (await waitFor(menu,'close menu')).click();
      await waitFor(home,'close');
    }, {cycle,close});
    if(cycle === 1 || cycle === 10 || cycle % 50 === 0 || cycle === iterations) {
      await cdp.send('HeapProfiler.collectGarbage');
      const {metrics} = await cdp.send('Performance.getMetrics');
      const value = key => metrics.find(m=>m.name===key).value;
      const sample = {cycle,seconds:(Date.now()-start)/1000,heap:value('JSHeapUsedSize'),
        nodes:value('Nodes'),listeners:value('JSEventListeners'),documents:value('Documents'),
        ...await page.evaluate(()=>window.stats)};
      console.log(JSON.stringify(sample));
      assert.equal(sample.opens,cycle);
      assert.equal(sample.closes,cycle);
      assert(sample.previews>=cycle*3);
      assert(sample.pages>=cycle*2);
      assert.deepEqual(errors,[]);
      if(cycle === 50) warm = sample;
      if(warm) {
        assert(sample.heap < warm.heap + 12*1024*1024, 'retained JS heap');
        assert(sample.nodes < warm.nodes + 2000, 'detached DOM');
        assert(sample.listeners < warm.listeners + 256, 'event listener growth');
        assert(sample.documents === warm.documents, 'document growth');
        assert.equal(sample.bridgeListeners,warm.bridgeListeners,'bridge listener growth');
      }
    }
  }
  console.log('PASS desktop open, change preview and close',iterations);
} finally {
  await browser.close();
}
