import {hitRanges} from './query.mjs';

export function SearchHit({value,terms}) {
  const spans=hitRanges(value,terms);
  if(!spans.length) return value;
  const out=[];let end=0;
  for(const [a,b] of spans) {
    if(a>end) out.push(value.slice(end,a));
    out.push(<mark className="search-hit" key={a}>{value.slice(a,b)}</mark>);end=b;
  }
  return <>{out}{value.slice(end)}</>;
}
