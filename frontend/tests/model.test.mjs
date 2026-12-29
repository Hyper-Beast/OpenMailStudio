import test from 'node:test';
import assert from 'node:assert/strict';
import { beginScan, nextBatch, parseQuery, scanItem } from '../src/search.mjs';
import { defaultIncludeBody,highlightTerms,hitRanges } from '../src/query.mjs';
import {compileFilters,keepFields,filetimeEpochMs} from '../src/searchFilters.mjs';
import { items } from '../src/mailbox.mjs';
import { extra, languages, resolveLanguage, translate } from '../src/locale.mjs';
import {displaySubject,listDateFormatter,mailTimestamp,attachmentSize,mailRuns} from '../src/mailDisplay.mjs';
import {recipientGroups} from '../src/recipientDisplay.mjs';
import {folderTree,firstFolder} from '../src/folderView.mjs';
import {MailWindow,ROW} from '../src/mailWindow.mjs';
import {mailSaveResult} from '../src/mailSave.mjs';

test('mail rows include the year only outside the current local year in all languages',()=>{
  const now=new Date(2026,0,1);
  for(const lang of languages){
    const format=listDateFormatter(lang);
    assert.equal(format(null,now),'');
    for(const date of [new Date(2025,11,21),new Date(2026,11,21),new Date(2027,11,21),
                       new Date(2025,11,31,23,59),now]){
      const options={month:'short',day:'numeric'};
      if(date.getFullYear()!==2026)options.year='numeric';
      assert.equal(format(+date,now),date.toLocaleDateString(lang,options));
    }
  }
});

test('saved source limitations stay distinct from plain success in every locale',()=>{
  const cleaned=mailSaveResult({status:'ok',data:{notices:['eml_export.subject_cleaned',
    'eml_export.display_name_cleaned','eml_export.attachment_name_cleaned']}});
  assert.deepEqual(cleaned.notices,['mailSubjectCleaned','mailDisplayNameCleaned','mailAttachmentNameCleaned']);
  assert.equal(cleaned.level,'warning');
  const result=mailSaveResult({status:'ok',data:{notices:['eml_export.address_non_smtp','eml_export.address_resolution_incomplete','eml_export.rtf_body','eml_export.source_record','eml_export.identifier_mapped','eml_export.ole_attachment','eml_export.source_resource_missing','eml_export.message_template','eml_export.transport_line_archived','eml_export.protected_content','eml_export.calendar_exception_content_absent','eml_export.calendar_timezone_metadata']}});
  assert.equal(result.notices.length,12);
  assert.equal(result.level,'warning');
  assert.equal(result.key,'mailSavedWithNotes');
  for(const language of languages) {
    const t=translate(language);
    for(const key of [result.key,...result.notices,...cleaned.notices,'mailAddressMissing','mailRecipientsAbsent']) {
      assert.notEqual(t(key),key);
      assert.ok(t(key).length>0);
    }
  }
  assert.deepEqual(mailSaveResult({status:'ok',data:{notices:[]}}),{key:'mailSaved'});
  assert.equal(mailSaveResult({status:'dismissed'}),null);
});

const settled=()=>new Promise(done=>setImmediate(done));
test('mark submitted terms in the right field, preserving case, UTF-16 offsets and overlaps',()=>{
  const fields=highlightTerms('到货 SOLID',{subject:'到货确',to:'BOB',filename:'photo.png'},false);
  assert.deepEqual(hitRanges('📨到货确认 到货 sOlId',fields.subject),[[2,5],[7,9],[10,15]]);
  assert.deepEqual(hitRanges('Bob',fields.subject),[]);
  assert.deepEqual(hitRanges('Bob',fields.to),[[0,3]]);
  assert.deepEqual(hitRanges('到货',fields.body),[]);
  assert.deepEqual(hitRanges('SoLiD',fields.filename),[]);
  assert.deepEqual(hitRanges('aaaaa',['aaa']),[[0,5]]);
  assert.deepEqual(hitRanges('到货',highlightTerms('到货',{},true).body),[[0,2]]);
});
const headers=(offset,total)=>({offset,total,items:Array.from({length:Math.min(50,total-offset)},(_,i)=>({nid:1+offset+i}))});
test('scrolling 6984 messages bounds retained headers, reloads evicted rows and preserves the reader',async()=>{
  const calls=[],model=new MailWindow(async(offset,count)=>{
    assert.equal(count,50);calls.push(offset);return headers(offset,6984);
  });
  model.viewport(0,ROW*12);model.connect(()=>{});await settled();
  assert.deepEqual(calls,[0]);model.choose(3);
  for(let i=50;i<6984;i+=50) {
    model.viewport(i*ROW,12*ROW);await settled();
    assert.equal(model.row(i).nid,i+1);
    assert.ok([...model.pages.values()].flat().length<=200);
    const [start,end]=model.range();assert.ok(end-start<=22);
  }
  assert.equal(model.row(0),undefined);
  assert.deepEqual(model.selected,{index:3,nid:4});
  assert.equal(model.pages.get(6950).length,34);
  model.viewport(0,12*ROW);await settled();
  assert.equal(calls.at(-1),0);assert.equal(model.row(3).nid,4);
  model.disconnect();assert.equal(model.pages.size,0);
});
test('fast jumps skip intermediate batches, support keyboard selection, and discard a late response',async()=>{
  let deliver;const calls=[],model=new MailWindow(offset=>{
    calls.push(offset);return new Promise(ok=>{deliver=()=>ok(headers(offset,6984));});
  });
  model.viewport(0,10*ROW);model.connect(()=>{});deliver();await settled();
  model.viewport(100*ROW,10*ROW);model.viewport(3000*ROW,10*ROW);
  model.viewport(6974*ROW,10*ROW);model.choose(6983);
  deliver();await settled();assert.deepEqual(calls,[0,100,6950]);
  deliver();await settled();assert.equal(model.selected.nid,6984);
  model.viewport(4000*ROW,10*ROW);model.disconnect();deliver();await settled();
  assert.equal(model.pages.size,0);assert.equal(model.selected.nid,6984);
});
test('a failed batch can be retried without dropping the active selection',async()=>{
  let fail=true;const model=new MailWindow(async offset=>{
    if(offset===50 && fail) throw Error('busy');return headers(offset,70);
  });
  model.viewport(0,10*ROW);model.connect(()=>{});await settled();model.choose(2);
  model.viewport(60*ROW,10*ROW);await settled();assert.equal(model.error.code,'busy');
  fail=false;model.retry();await settled();assert.equal(model.row(69).nid,70);
  assert.equal(model.error,null);assert.equal(model.selected.nid,3);
});

test('running search reveals the first hit, keeps visible rows and reader during growth, and discards an abandoned search',async()=>{
  const waiting=[];
  const excerpt={before:'记录：',term:'备用文字',after:'。'};
  const model=new MailWindow((offset,count,live,through,anchor)=>new Promise(ok=>{
    waiting.push(()=>ok({offset,total:through,items:Array.from({length:Math.min(count,through-offset)},
      (_,i)=>({nid:through-offset-i,...(through-offset-i===1?{match_excerpt:excerpt}:{})})),...(anchor?{anchor_index:through-anchor}:{})}));
  }),true);
  model.viewport(0,10*ROW);model.connect(()=>{});
  model.reveal(1);waiting.shift()();await settled();
  assert.equal(model.row(0).nid,1);assert.equal(model.total,1);
  model.reveal(3);assert.equal(model.row(0).nid,1);
  model.reveal(6);waiting.shift()();await settled();
  assert.equal(model.row(0).nid,3);assert.deepEqual(model.selected,{nid:1,index:2,excerpt});
  model.choose(1);waiting.shift()();await settled(); // The in-flight snapshot anchored the old selection.
  waiting.shift()();await settled();
  assert.equal(model.total,6);assert.deepEqual(model.selected,{nid:2,index:4});
  model.reveal(10);model.disconnect();waiting.shift()();await settled();
  assert.equal(model.pages.size,0);assert.equal(model.total,6);assert.equal(model.error,null);
});

test('filtered hits can grow from zero and visible pages stay in one sort order across a batch boundary',async()=>{
  const model=new MailWindow(async(offset,count,live,through,anchor)=>{
    const total=Math.floor(through/2);
    return {offset,total,items:Array.from({length:Math.min(count,total-offset)},(_,i)=>({nid:2*(total-offset-i)})),
      ...(anchor?{anchor_index:total-anchor/2}:{})};
  },true);
  model.viewport(0,10*ROW);model.connect(()=>{});model.reveal(1);await settled();
  assert.equal(model.total,0);assert.equal(model.selected,null);
  model.reveal(120);await settled();
  model.viewport(48*ROW,10*ROW);await settled();
  model.choose(50);const chosen=model.selected.nid;
  model.reveal(126);await settled();
  const [start,end]=model.range();
  for(let i=start;i<end;i++) assert.equal(model.row(i).nid,126-2*i);
  assert.equal(model.total,63);assert.deepEqual(model.selected,{nid:chosen,index:53});
});

test('mail view keeps empty user folders and real depth; all OST folders can still be selected',()=>{
  const folders=[{nid:10,parent:0,mail_visible:false},{nid:11,parent:10,mail_visible:true,normal:3},
    {nid:12,parent:11,mail_visible:true,normal:0},{nid:20,parent:10,mail_visible:false,normal:87},
    {nid:21,parent:20,mail_visible:false,normal:0}];
  const visible=folderTree(folders);
  assert.deepEqual(visible.map(f=>[f.nid,f.depth]),[[11,0],[12,1]]);
  assert.equal(firstFolder(visible),11);
  assert.equal(firstFolder([...visible,{nid:30,inbox:true,normal:0}]),30);
  assert.deepEqual(folderTree(folders,true).map(f=>f.nid),[10,11,12,20,21]);
});

test('default PST view hides empty branches but keeps the path to mail and uncertain folders',()=>{
  const folders=[{nid:1,parent:0,mail_visible:false,normal:0},
    {nid:11,parent:10,normal:0},{nid:12,parent:11,normal:2},{nid:13,parent:10,normal:0},
    {nid:14,parent:13,normal:0,associated:8},{nid:10,parent:1,normal:0},
    {nid:15,parent:10,normal:0,state:'corrupt'},{nid:16,parent:10,normal:0,mail_visible:false}];
  const compact=folderTree(folders,false,'pst');
  assert.deepEqual(compact.map(f=>[f.nid,f.depth]),[[10,0],[11,1],[12,2],[15,1]]);
  assert.equal(firstFolder(compact),12);
  assert.equal(folderTree(folders,true,'pst').length,folders.length);
  assert.deepEqual(folderTree([{nid:1,parent:0,normal:0}],false,'pst'),[]);
});

test('collapsed envelope shows twenty across roles; expanding preserves same-name addresses and roles',()=>{
  const people=Array.from({length:19},(_,i)=>({role:'to',name:'Person '+i,address:''}));
  people.push({role:'cc',name:'林明',address:'lin@a.invalid'},{role:'cc',name:'林明',address:'lin@b.invalid'},
    {role:'bcc',name:'',address:'archive@c.invalid'});
  assert.equal(Object.values(recipientGroups(people,false)).flat().length,20);
  assert.deepEqual(recipientGroups(people,false).cc,['林明 <lin@a.invalid>']);
  assert.deepEqual(recipientGroups(people,true).cc,['林明 <lin@a.invalid>','林明 <lin@b.invalid>']);
  assert.deepEqual(recipientGroups(people,true).bcc,['archive@c.invalid']);
});

test('attachment cards use compact declared sizes',()=>{
  assert.deepEqual([4232,3658,5,0,1572864].map(n=>attachmentSize(n,'zh-CN')),['4 KB','4 KB','1 KB','0 KB','1.5 MB']);
});
test('offline links preserve signed queries, adjacent punctuation and selectable text',()=>{
  const url='https://example.invalid/a(b)?x=%2B&k=a+b%3D';
  const text='下载：('+url+'). 下一个 https://example.invalid/z。file:///a';
  const runs=mailRuns(text);
  assert.deepEqual(runs.filter(x=>x.url).map(x=>x.text),[url,'https://example.invalid/z']);
  assert.equal(runs.map(x=>x.text).join(''),text);
  assert.equal(mailRuns('javascript:alert(1) file:///sample.txt').some(x=>x.url),false);
});

test('stored MAPI prefix metadata is invisible; actual prefixes and Unicode subjects survive', () => {
  assert.equal(displaySubject('\u0001\u0005RE: 校样'),'RE: 校样');
  assert.equal(displaySubject('\u0001\u0001📬 原标题'),'📬 原标题');
  assert.equal(displaySubject('FW: RE: 原标题'),'FW: RE: 原标题');
  assert.equal(displaySubject('\u0001\u0001'),'');
});

test('reader weekday and 24-hour timestamp refer to the same local day across midnight', () => {
  assert.equal(mailTimestamp(Date.UTC(2019,10,28,15,7),'zh-Hans','Asia/Taipei'),'2019/11/28 (周四) 23:07');
  assert.equal(mailTimestamp(Date.UTC(2026,10,24,16,5),'zh-Hans','Asia/Taipei'),'2026/11/25 (周三) 00:05');
  assert.equal(mailTimestamp(Date.UTC(2026,10,24,16,5),'zh-Hans','America/New_York'),'2026/11/24 (周二) 11:05');
});

function complete(query, body, scope = 'folder', folder = 'inbox') {
  let s = beginScan(query, parseQuery(query), folder, scope, body);
  while (s.status === 'running') s = nextBatch(s);
  return s;
}

test('query limits use UTF-8 bytes and Unicode whitespace; folding is ASCII-only', () => {
  assert.deepEqual(parseQuery('  ÉDITOR　PARK\u0085码头  '), ['Éditor', 'park', '码头']);
  for (const q of ['', 'a\0b', 'a '.repeat(17), '中'.repeat(86), 'a'.repeat(256) + ' '.repeat(769)])
    assert.equal(parseQuery(q), null);
  assert.equal(parseQuery('中'.repeat(85) + 'a')[0].length, 86);
});

test('terms can match different headers; no body is loaded until needed', () => {
  const item = items.get('inbox:0');
  const forbidden = () => assert.fail('unexpected body load');
  assert.deepEqual(scanItem(item, ['mira', '现场', 'editors@'], true, forbidden), {match:true, incomplete:false});
  assert.equal(scanItem(item, ['排印'], false, forbidden).match, false);
  assert.equal(complete('North-Pier-route.pdf', true, 'all').hits.length, 0);
});

test('ordinary searches skip bodies; opting in finds body-only matches', () => {
  assert.deepEqual(complete('排印', defaultIncludeBody, 'all').hits, []);
  assert.deepEqual(complete('排印', true).hits, ['inbox:0']);
  const result = complete('排印', true, 'all');
  assert.deepEqual(result.hits, ['inbox:0', 'samples:2']);
  assert.equal(result.checked, 202);
  assert.equal(result.incomplete, 4);
});
test('filter-only searches narrow the correct fields before opening a body',()=>{
  const item=items.get('inbox:0'),forbidden=()=>assert.fail('unexpected body load');
  const draft={from:'MIRA',to:'desk@',attachment:'1',filename:'route.pdf',body:'排印'};
  const metadata=compileFilters(keepFields(draft,['from','to','attachment','filename']));
  assert.equal(scanItem(item,[],false,forbidden,metadata).match,true);
  assert.equal(scanItem(item,[],false,forbidden,{...metadata,to:'mira',body:'排印'}).match,false);
  assert.equal(scanItem(item,[],false,undefined,compileFilters(draft)).match,true);
  assert.deepEqual(compileFilters({attachment:'0',sizeMin:'1',sizeEnd:'1'}),{attachment:false,sizeMin:1024,sizeEnd:1025});
});
test('date filters include the whole local end day and reject inverted or invalid ranges',()=>{
  const c=compileFilters({dateMin:'2026-11-24',dateEnd:'2026-11-24'});
  assert.deepEqual(c,{dateMin:new Date(2026,10,24).getTime()+filetimeEpochMs,dateEnd:new Date(2026,10,25).getTime()+filetimeEpochMs});
  assert.equal(compileFilters({dateMin:'2026-11-25',dateEnd:'2026-11-24'}),null);
  assert.equal(compileFilters({dateMin:'2026-02-30'}),null);
  assert.equal(compileFilters({subject:'文'.repeat(86)}),null);
});

test('subfolder scope includes its root and descendants, excluding sibling folders', () => {
  assert.equal(complete('example.invalid',false,'folder','projects').checked,3);
  const tree = complete('example.invalid',false,'subfolders','projects');
  assert.equal(tree.checked,15);
  assert.deepEqual(new Set(tree.hits.map(id => items.get(id).folder)),new Set(['projects','pier']));
  assert.equal(complete('example.invalid',false,'subfolders','pier').checked,12);
});

test('all shell languages have complete labels with matching placeholders', () => {
  assert.equal(languages.length, 10);
  for (const tag of ['pt', 'pt-BR', 'pt-PT']) assert.equal(resolveLanguage([tag]), 'pt-BR');
  for (const [key, row] of Object.entries(extra)) {
    assert.equal(row.length, languages.length, key);
    const tokens = value => (value.match(/\{\d+\}/g)||[]).sort();
    for (const value of row) assert.deepEqual(tokens(value), tokens(row[0]), key);
  }
  for (const lang of languages) {
    for (const key of Object.keys(extra)) assert.ok(translate(lang)(key).trim());
    assert.match(translate(lang)('search_counts', 12, 3), /12/);
    const t=translate(lang);
    assert.ok(t('nestedFileHint').includes(t('openMailFile')),lang);
    assert.ok(t('presetHint').includes(t('saveCurrent')),lang);
    assert.ok(t('search_button').trim(),lang);
    for(const key of ['viewer_source_changed','viewer_read_failed','viewer_worker_failed','checkReadFailed'])
      assert.doesNotMatch(t(key),/\bOST\b/i);
  }
  assert.deepEqual(['zh-TW', 'zh-CN', 'de-CH', 'pl'].map(tag => resolveLanguage([tag])), ['zh-Hant', 'zh-Hans', 'de', 'en']);
});
