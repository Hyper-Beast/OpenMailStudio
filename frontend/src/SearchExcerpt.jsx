import {SearchHit} from './SearchHit.jsx';

export function SearchExcerpt({value,t,compact=false,terms}) {
  const label=t(({subject:'viewer_subject',from:'viewer_sender',to:'viewer_to',cc:'viewer_cc',bcc:'bcc',filename:'attachmentName',recipient:'otherRecipients'})[value.field] || 'bodyKeywords');
  terms=terms?.[value.field];
  const title=label+' · '+value.before+value.term+value.after+(value.possible?' · '+t('uncertainBodyHit'):'');
  const singleLine=text=>text.replace(/\s+/gu,' ');
  if(compact) return <span className="search-excerpt compact-excerpt" data-hint={title} aria-label={title}>
    <span className="excerpt-before"><SearchHit value={Array.from(singleLine(value.before)).slice(-10).join('')} terms={terms}/></span>
    <mark className="search-hit">{value.term}</mark><span className="excerpt-after"><SearchHit value={singleLine(value.after)} terms={terms}/></span></span>;
  return <span className="search-excerpt" data-hint={title}>
    <b>{label}</b>{' · '}<SearchHit value={value.before} terms={terms}/><mark className="search-hit">{value.term}</mark><SearchHit value={value.after} terms={terms}/></span>;
}
