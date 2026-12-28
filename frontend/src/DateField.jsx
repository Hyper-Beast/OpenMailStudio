import {useMemo,useRef,useState} from 'react';
import {Popover,PopoverSurface,PopoverTrigger} from '@fluentui/react-components';
import {Calendar16Regular} from '@fluentui/react-icons';
import {Calendar} from '@fluentui/react-calendar-compat';
import {useOverlayBounds} from './MenuSurface.jsx';

function stringsFor(lang,t) {
  const names=(key,style,count)=>{
    const format=new Intl.DateTimeFormat(lang,{[key]:style,calendar:'gregory'});
    return Array.from({length:count},(_,i)=>format.format(key==='month'?new Date(2023,i,1):new Date(2023,0,i+1)));
  };
  return {
    months:names('month','long',12),shortMonths:names('month','short',12),
    days:names('weekday','long',7),shortDays:names('weekday','narrow',7),
    goToToday:t('today'),todayDateFormatString:t('today')+' {0}',selectedDateFormatString:'{0}',
    prevMonthAriaLabel:t('previous'),nextMonthAriaLabel:t('next'),
    prevYearAriaLabel:t('previous'),nextYearAriaLabel:t('next'),
    prevYearRangeAriaLabel:t('previous'),nextYearRangeAriaLabel:t('next'),
    closeButtonAriaLabel:t('close')
  };
}

// Calendar works with local dates. Passing a UTC midnight here would shift
// a selection by a day for users west of Greenwich.
const local=value=>value?new Date(value+'T00:00:00'):undefined;
const iso=date=>[String(date.getFullYear()).padStart(4,'0'),...[
  date.getMonth()+1,date.getDate()].map(n=>String(n).padStart(2,'0'))].join('-');

export function DateField({t,lang=document.documentElement.lang||'en',label,value,onChange,
  min='0001-01-01',max='9999-12-31',display}) {
  const [open,setOpen]=useState(false);
  const input=useRef(null);
  const observe=useOverlayBounds();
  const strings=useMemo(()=>stringsFor(lang,t),[lang,t]);
  const caption=t('calendar')+' · '+label;
  function close(){
    setOpen(false);
    input.current?.focus({preventScroll:true});
  }
  function key(e){
    if(e.key==='F4'||(e.altKey&&e.key==='ArrowDown')||e.key===' '){
      e.preventDefault();setOpen(true);
    }
  }
  return <span className={'date-field'+(display?' archive-date':'')}>
    <input type="date" ref={input} lang={lang} aria-label={label} min={min} max={max} value={value}
      onKeyDown={key} onChange={e=>onChange(e.target.value,e.target.validity.valid)}/>
    {display&&<span aria-hidden="true">{display}</span>}
    <Popover open={open} onOpenChange={(_,data)=>setOpen(data.open)}
      mountNode={input.current?.closest('dialog[open]')||undefined}
      positioning={{position:'below',align:'end',strategy:'fixed',target:input.current||undefined}}>
      <PopoverTrigger disableButtonEnhancement>
        <button type="button" className="date-trigger" aria-label={caption} data-hint={caption}><Calendar16Regular/></button>
      </PopoverTrigger>
      <PopoverSurface ref={observe} className="date-panel" data-workspace-menu="" aria-label={caption}
        style={{padding:4,maxHeight:'calc(100dvh - 16px)',overflow:'auto'}}
        onKeyDownCapture={e=>{if(e.key==='Escape'){e.preventDefault();e.stopPropagation();close();}}}>
        <Calendar strings={strings} showMonthPickerAsOverlay firstDayOfWeek={new Intl.Locale(lang).getWeekInfo?.().firstDay%7||0}
          value={local(value)} minDate={local(min)} maxDate={local(max)}
          onSelectDate={day=>{onChange(iso(day),true);close();}}/>
      </PopoverSurface>
    </Popover>
  </span>;
}
