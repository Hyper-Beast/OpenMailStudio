import {useState} from 'react';
import {Menu,MenuItem,MenuList,MenuTrigger} from '@fluentui/react-components';
import {MenuPopover} from './MenuSurface.jsx';
import { ChevronDown16Regular, Document20Regular, DocumentPdf24Regular, Table24Regular, Save20Regular, MailRead24Regular, Warning20Regular } from '@fluentui/react-icons';
import {PopoutButton} from './PopoutButton.jsx';
import {mailTimestamp} from './mailDisplay.mjs';
import {PlainBody} from './PlainBody.jsx';
import {SearchHit} from './SearchHit.jsx';

export function Avatar({item}) {
  const initials = item.person.trim().split(/\s+/u).slice(0,2).map(s => Array.from(s)[0]).join('');
  return <span aria-hidden="true" className={'avatar tone-' + item.color}>{initials || '—'}</span>;
}
// Original HTML is never inserted into React's document. A native reader may supply a viewport.
export function Letter({item,t,lang,popout,body='',files=[],warnings=[],bodyViewport,onFileAction,onSaveMail,onSavePdf,hideSaveMail,canExportMsg,onCancelSave,savingMail=false,saving=false,envelope,headerNote,terms}) {
  if (!item) return <div className="blank"><MailRead24Regular/><p>{t('chooseItem')}</p></div>;
  return <article className={'letter'+(bodyViewport?' letter-rich':'')} key={item.id}>
    <header className="letter-top">
      <div className="subject-group">
        <h1 id="message-subject"><SearchHit value={item.subject || '—'} terms={terms?.subject}/></h1>
        {popout && <PopoutButton label={t('popout')} onClick={()=>popout(item)}/>}
        {onSaveMail || onSavePdf ? <Menu><MenuTrigger disableButtonEnhancement>
          <button type="button" className="icon-button" disabled={savingMail} aria-label={t('saveMail')} data-hint={t('saveMail')}><Save20Regular/></button>
        </MenuTrigger><MenuPopover><MenuList>
          {onSaveMail&&<><MenuItem onClick={()=>onSaveMail('eml')}>{t('saveEml')}</MenuItem>
          {canExportMsg?<MenuItem onClick={()=>onSaveMail('msg')}>MSG (*.msg)</MenuItem>:
            <MenuItem disabled>{t('saveMsgPending')}</MenuItem>}</>}
          {onSavePdf&&<MenuItem onClick={onSavePdf}>{t('singleMailAs','PDF')}</MenuItem>}
        </MenuList></MenuPopover></Menu> : !hideSaveMail && <span className="message-action">
          <button type="button" className="icon-button" aria-label={t('saveMailUnavailable')} data-hint={t('saveMailUnavailable')} aria-disabled="true"><Save20Regular/></button>
        </span>}
        {savingMail && <button type="button" onClick={onCancelSave}>{t('cancelMailSave')}</button>}
      </div>
    </header>
    <div className="letter-content">
      <div className="byline"><Avatar item={item}/>
        <div className="sender"><b><SearchHit value={item.person || '—'} terms={terms?.from}/></b>
          {item.address && <span>&lt;<SearchHit value={item.address} terms={terms?.from}/>&gt;</span>}</div>
        {headerNote && <small className="header-note">{headerNote}</small>}
        {envelope || <dl className="envelope">
          <div><dt>{t('viewer_to')}</dt><dd>{item.to || ''}</dd></div>
          {item.cc && <div><dt>{t('viewer_cc')}</dt><dd>{item.cc}</dd></div>}
        </dl>}
        {item.date != null && <time dateTime={new Date(item.date).toISOString()} data-hint={t('viewer_date')}>{mailTimestamp(item.date,lang)}</time>}
      </div>
      {files.length > 0 && <AttachmentStrip key={item.id} {...{files,t,onFileAction,saving}} terms={terms?.filename}/>}
      <div className="body-text" tabIndex={0} aria-label={t('pane')}>
        {warnings.map(key => <div className="notice" key={key}><Warning20Regular/>{t(key)}</div>)}
        {bodyViewport || (body && <PlainBody text={body} terms={terms?.body}/>)}
      </div>
    </div>
  </article>;
}

export function AttachmentStrip({files,t,onFileAction,saving,terms}) {
  const [selected,select]=useState(null);
  const [popup,setPopup]=useState(null);
  const active=popup && files.find(f=>(f.id??f.name)===popup.id);
  const save=op=>{setPopup(null);onFileAction(op,active);};
  return <div className="letter-files" aria-busy={saving}>{files.map(file=>{
    const name=file.name || t('viewer_attachment'), id=file.id ?? name;
    const pdf=/\.pdf$/i.test(name), sheet=/\.(csv|xlsx?|ods)$/i.test(name);
    const menu=(e,pointer=false)=>{
      e.preventDefault();
      if(!onFileAction || saving) return;
      select(id);
      const anchor=e.target.closest('button')||e.currentTarget;
      const {clientX:x,clientY:y}=e;
      const target=pointer && (x||y)?{getBoundingClientRect:()=>new DOMRect(x,y,0,0)}:anchor;
      setPopup({id,anchor,target});
    };
    const hint=onFileAction?t(file.nestedHint?'nestedFileHint':file.available?'attachmentOpenHint':file.unavailableReason||'attachmentUnavailable'):undefined;
    const open=()=>{if(onFileAction && file.available && !saving) onFileAction('open_attachment',file);};
    return <div className="attachment" key={id} data-selected={selected===id} onContextMenu={e=>menu(e,true)}>
      <button className="file-main" type="button" disabled={!onFileAction || saving}
        aria-label={name} aria-description={hint} aria-pressed={selected===id} data-hint={hint?hint+' · '+name:name}
        onClick={()=>select(id)} onDoubleClick={open} onKeyDown={e=>{
          if(e.key==='Enter'){e.preventDefault();select(id);open();}
          else if((e.key==='F10' && e.shiftKey) || e.key==='ContextMenu')menu(e);
        }}>
        <span aria-hidden="true" className={'file-icon '+(pdf?'pdf':sheet?'sheet':'')}>
          {file.icon?<img src={file.icon} alt="" draggable={false}/>:file.kind==='message'?<MailRead24Regular/>:pdf?<DocumentPdf24Regular/>:sheet?<Table24Regular/>:<Document20Regular/>}
        </span>
        <span className="file-label"><span><SearchHit value={name} terms={terms}/></span>{(file.size || file.kind==='message') && <small>{file.size}{file.size && file.kind==='message' && ' · '}{file.kind==='message' && t('embeddedMessage')}</small>}</span>
      </button>
      {onFileAction && <button type="button" className="file-more" disabled={saving} aria-haspopup="menu" aria-expanded={active===file}
        aria-label={t('attachmentActions')+' · '+name} data-hint={t('attachmentActions')} onClick={e=>menu(e)}>
        <ChevronDown16Regular/>
      </button>}
    </div>;
  })}
    {active && !saving && <Menu open closeOnScroll positioning={{target:popup.target,align:'start',strategy:'fixed'}}
      onOpenChange={(e,data)=>{
        if(data.open)return;
        setPopup(null);
        if(e.key==='Escape')popup.anchor.focus({preventScroll:true});
      }}>
      <MenuPopover><MenuList aria-label={t('attachmentActions')}>
        <MenuItem disabled={!active.available} onClick={()=>save('save_attachment')}>{t('attachmentSaveAs')}</MenuItem>
        <MenuItem disabled={!files.some(f=>f.available)} onClick={()=>save('save_all')}>{t('attachmentSaveAll')}</MenuItem>
      </MenuList></MenuPopover>
    </Menu>}
  </div>;
}
