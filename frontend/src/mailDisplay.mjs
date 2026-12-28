// MS-PST PidTagSubject may start with U+0001 and a one-character prefix count.
// The display prefix itself ("RE: ", "FW: ", etc.) follows those two code units.
export function displaySubject(value = '') {
  return value.charCodeAt(0) === 1 && value.length >= 2 ? value.slice(2) : value;
}

export function listDateFormatter(lang) {
  const options={month:'short',day:'numeric'};
  const short=new Intl.DateTimeFormat(lang,options);
  const full=new Intl.DateTimeFormat(lang,{...options,year:'numeric'});
  return (ms,now=new Date())=>{
    if(ms==null)return '';
    const date=new Date(ms);
    if(!Number.isFinite(date.getTime()))return '';
    return (date.getFullYear()===now.getFullYear()?short:full).format(date);
  };
}

export function mailTimestamp(ms,lang,timeZone) {
  const fmt = opts => new Intl.DateTimeFormat(lang,{timeZone,...opts});
  const weekday = fmt({weekday:'short'}).format(ms);
  const date = fmt({year:'numeric',month:'numeric',day:'numeric'}).format(ms);
  const time = fmt({hour:'2-digit',minute:'2-digit',hourCycle:'h23'}).format(ms);
  return [date,'('+weekday+')',time].join(' ');
}

export function attachmentSize(bytes,lang) {
  const mb=bytes>=1024*1024, n=mb?bytes/1048576:bytes?Math.max(1,Math.round(bytes/1024)):0;
  return new Intl.NumberFormat(lang,{maximumFractionDigits:mb?1:0}).format(n)+(mb?' MB':' KB');
}

// Keep the source spelling, percent escapes and signed query string untouched.
export function mailRuns(text) {
  const runs=[]; let pos=0;
  for(const m of text.matchAll(/\bhttps?:\/\/[^\s<>"\p{Cc}，。；！？、【】「」]+/giu)) {
    let url=m[0].replace(/[.,;:!?'’”]+$/u,'');
    for(const [left,right] of [['(',')'],['[',']']]) {
      let excess=url.split(right).length-url.split(left).length;
      while(excess-->0 && url.endsWith(right))url=url.slice(0,-1);
    }
    try { if(!new URL(url).hostname) continue; } catch { continue; }
    if(m.index>pos)runs.push({text:text.slice(pos,m.index)});
    runs.push({text:url,url:true}); pos=m.index+url.length;
  }
  if(pos<text.length)runs.push({text:text.slice(pos)});
  return runs;
}
