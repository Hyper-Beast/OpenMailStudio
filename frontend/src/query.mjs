export const defaultIncludeBody = false;
export const fold = text => text.replace(/[A-Z]/g, letter => letter.toLowerCase());
const utf8 = new TextEncoder();
export function parseQuery(text) {
  if (text.includes('\0') || (text.isWellFormed && !text.isWellFormed()) || utf8.encode(text).length > 1024) return null;
  const terms = fold(text).split(/\p{White_Space}+/u).filter(Boolean);
  return terms.length && terms.length <= 16 && terms.every(t => utf8.encode(t).length <= 256) ? terms : null;
}

// Build once per submitted query, not from the draft while the previous results are showing.
export function highlightTerms(text,criteria={},includeBody=false) {
  const general=parseQuery(text)||[];
  return Object.fromEntries(['subject','from','to','cc','bcc','body','filename'].map(field=>
    [field,[...new Set([...(field==='filename' || (field==='body' && !includeBody)?[]:general),
      ...(parseQuery(criteria[field]||'')||[])])]]));
}
export function hitRanges(value,terms) {
  if(!value || !terms?.length) return [];
  const text=fold(value);
  // Merge overlapping occurrences (including self-overlaps) without changing original offsets.
  const spans=[];
  for(const term of terms) {
    if(!term) continue;
    for(let at=text.indexOf(term);at!==-1;at=text.indexOf(term,at+1)) spans.push([at,at+term.length]);
  }
  spans.sort((a,b)=>a[0]-b[0]);
  const merged=[];
  for(const span of spans) {
    const prev=merged.at(-1);
    if(prev && span[0]<=prev[1]) prev[1]=Math.max(prev[1],span[1]);else merged.push(span);
  }
  return merged;
}
