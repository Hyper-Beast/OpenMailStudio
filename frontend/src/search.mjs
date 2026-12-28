import { attachments, folders, items, lists, readBody } from './mailbox.mjs';

import {fold,parseQuery} from './query.mjs';
import {filetimeEpochMs} from './searchFilters.mjs';
export {parseQuery} from './query.mjs';

export function scanItem(item, terms, includeBody, load = readBody, criteria={}) {
  const miss={match:false,incomplete:false};
  const within=(q,fields)=>!q || parseQuery(q).every(term=>fields.some(s=>fold(s).includes(term)));
  const date=item.date+filetimeEpochMs;
  if((criteria.attachment!==undefined && item.hasAttachment!==criteria.attachment) ||
    date<criteria.dateMin || date>=criteria.dateEnd ||
    !within(criteria.subject,[item.subject]) || !within(criteria.from,[item.person,item.address]) ||
    !within(criteria.to,[item.to]) || !within(criteria.cc,[item.cc]) ||
    (criteria.filename && !within(criteria.filename,attachments(item).map(a=>a.name)))) return miss;
  const header = [item.subject, item.person, item.address, item.to, item.cc].map(fold);
  const remaining = terms.filter(t => !header.some(field => field.includes(t)));
  if (!remaining.length && !criteria.body) return { match: true, incomplete: false };
  if (!includeBody && remaining.length) return miss;
  const body = fold(load(item));
  return { match: remaining.every(t => body.includes(t)) && within(criteria.body,[body]),
    incomplete: ['missing', 'corrupt', 'partial', 'rtf'].includes(item.state) };
}

function subtreeIds(folder) {
  return lists[folder].concat(folders.filter(f => f.parent === folder).flatMap(f => subtreeIds(f.id)));
}
export function beginScan(query, terms, folder, scope, includeBody,criteria={}) {
  const ids = scope === 'all' ? Array.from(items.keys()) : scope === 'subfolders' ? subtreeIds(folder) : lists[folder];
  return { query, terms, includeBody, scope, folder, ids, criteria,
    checked: 0, hits: [], incomplete: 0, status: 'running' };
}
export function nextBatch(scan, count = 12) {
  if (scan.status !== 'running') return scan;
  const stop = Math.min(scan.ids.length, scan.checked + count);
  const hits = [...scan.hits];
  let incomplete = scan.incomplete;
  for (const id of scan.ids.slice(scan.checked, stop)) {
    const result = scanItem(items.get(id), scan.terms, scan.includeBody, readBody, scan.criteria);
    if (result.match) hits.push(id);
    incomplete += Number(result.incomplete);
  }
  return { ...scan, checked: stop, hits, incomplete, status: stop === scan.ids.length ? 'done' : 'running' };
}
