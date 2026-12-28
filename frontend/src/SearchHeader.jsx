import { useEffect, useRef, useState } from 'react';
import { Menu, MenuItemRadio, MenuList, MenuTrigger } from '@fluentui/react-components';
import {MenuPopover} from './MenuSurface.jsx';
import { ArrowLeft20Regular, ChevronDown16Regular, Clock20Regular, Dismiss20Regular, Filter20Regular, Search20Regular } from '@fluentui/react-icons';
import {SearchFilters,initialFields} from './SearchFilters.jsx';
import {compileFilters,filters as filterFields} from './searchFilters.mjs';
import {SavedSearches} from './SavedSearches.jsx';

const scopes = {all:'allFolders', folder:'currentFolder', subfolders:'subfolders'};
export function SearchHeader({t, prompt=t('search_prompt'), ready, query, changeQuery, submit, clear, scope, setScope, include, setInclude, draft,setDraft,recent, listRef, people=[], embedded=false, active=false}) {
  const root = useRef(null), input = useRef(null), previousFocus = useRef(null);
  const [editing, setEditing] = useState(false), [filters, setFilters] = useState(false);
  const [scopeOpen, setScopeOpen] = useState(false), [invalid, setInvalid] = useState(false);
  const [shown,setShown]=useState(initialFields),[picking,setPicking]=useState(false);
  const hasDraft=Object.values(draft).some(v=>v.trim());
  const composing = useRef(false), candidate = useRef(false), compositionEndTurn = useRef(null);
  const [highlight,setHighlight] = useState(-1);
  function resetIME() {
    clearTimeout(compositionEndTurn.current); compositionEndTurn.current = null;
    composing.current = false; candidate.current = false;
  }
  function collapse() {
    setEditing(false); setFilters(false); setPicking(false); setScopeOpen(false); setInvalid(false); setHighlight(-1);
  }
  useEffect(() => () => clearTimeout(compositionEndTurn.current), []);
  useEffect(() => {
    if (!editing) return;
    const outside = e => { if (!root.current?.contains(e.target)&&!e.target.closest('.date-panel,.choice-panel')) collapse(); };
    document.addEventListener('pointerdown',outside,true);
    return () => document.removeEventListener('pointerdown',outside,true);
  },[editing]);
  const matches = value => value.toLowerCase().includes(query.trim().toLowerCase());
  const history = recent.filter(matches);
  const suggestions = history.length ? history : people.filter(matches).slice(0,3);
  const listOpen = editing && !filters && !scopeOpen && !invalid && suggestions.length > 0;
  const label = t(history.length ? 'recentSearches' : 'suggestedSearches');
  function run(value) {
    if (composing.current) return;
    const criteria=compileFilters(draft);
    if(!criteria) {setInvalid('invalidFilters');setFilters(true);setPicking(false);return;}
    if (!submit(value,criteria)) { setInvalid(!value.trim()?'emptySearch':'invalidQuery'); return; }
    // Keep the caret in the combobox. Focusing it before collapsing also works
    // when submit came from a filter or suggestion that is about to unmount.
    input.current?.focus({preventScroll:true});
    collapse();
  }
  function leave() {
    clear(); collapse();
    requestAnimationFrame(() => {
      const previous = previousFocus.current;
      const target = previous?.isConnected && previous !== document.body && previous.getClientRects().length ? previous : listRef.current;
      target?.focus({preventScroll:true});
      if (document.activeElement === input.current) input.current.blur();
    });
  }
  const control = (key, Icon, action, attrs = {}) => <button type="button" className="search-control" aria-label={t(key)} data-hint={t(key)}
    onClick={action} {...attrs}><Icon/></button>;
  return <header className={embedded?'list-search':'masthead'}>
    {!embedded && <span className="app-wordmark" translate="no">OpenMailStudio</span>}
    <div className="search-shell" role="search" ref={root} data-editing={editing}
      onFocus={e => { if (!e.currentTarget.contains(e.relatedTarget)) previousFocus.current = e.relatedTarget; }}
      onBlur={e => { if (e.relatedTarget && !e.currentTarget.contains(e.relatedTarget)&&!e.relatedTarget.closest?.('.date-panel,.choice-panel')) collapse(); }}
      onKeyDown={e => { if (e.key === 'Escape' && !scopeOpen && !composing.current && !e.nativeEvent.isComposing && !e.defaultPrevented) {
        if(e.target.closest('.fui-Dropdown [aria-expanded=true]'))return;
        e.preventDefault();
        if(picking){setPicking(false);return;}
        if(filters){setFilters(false);setInvalid(false);input.current.focus();return;}
        leave();
      } }}>
      {editing && <div className="scope-slot">
        <Menu inline positioning="below-start" open={scopeOpen} onOpenChange={(_,d) => {setScopeOpen(d.open); setHighlight(-1);}}
          checkedValues={{scope:[scope]}}>
          <MenuTrigger disableButtonEnhancement><button type="button" className="scope-trigger" aria-label={t('searchScope') + ': ' + t(scopes[scope])}>
            <span>{t(scopes[scope])}</span><ChevronDown16Regular/></button></MenuTrigger>
          <MenuPopover><MenuList aria-label={t('searchScope')}>
            {Object.entries(scopes).map(([key,text]) => <MenuItemRadio key={key} name="scope" value={key}
              onClick={() => {setScope(key); setHighlight(-1);}}>{t(text)}</MenuItemRadio>)}
          </MenuList></MenuPopover>
        </Menu>
      </div>}
      <div className="search-main">
        <div className="searchbox" onClick={() => { if (!editing && ready) input.current.focus(); }}>
          {editing ? control('back',ArrowLeft20Regular,leave) : <Search20Regular className="idle-search-icon"/>}
          <input ref={input} disabled={!ready} role="combobox" aria-autocomplete="list" aria-expanded={listOpen}
            aria-controls={listOpen ? 'query-suggestions' : undefined}
            aria-activedescendant={listOpen && highlight >= 0 && suggestions[highlight] ? 'query-option-'+highlight : undefined}
            aria-label={prompt} aria-invalid={!!invalid || undefined} aria-describedby={editing && !filters && !scopeOpen?'search-body-note':undefined}
            placeholder={active && !query?t('results'):prompt} autoComplete="off" value={query}
            onFocus={() => setEditing(true)} onClick={() => setEditing(true)}
            onChange={e => {setEditing(true); setInvalid(false); setHighlight(-1); setFilters(false);
              if (!e.target.value && !hasDraft && !composing.current && !e.nativeEvent.isComposing) clear(); else changeQuery(e.target.value);
            }}
            onCompositionStart={() => { resetIME(); composing.current = true; }}
            onCompositionEnd={() => {composing.current = false; clearTimeout(compositionEndTurn.current);
              compositionEndTurn.current = setTimeout(() => {compositionEndTurn.current = null;},0);}}
            onKeyUp={e => { if (e.key === 'Enter' || e.keyCode === 13) candidate.current = false; }}
            onBlur={resetIME}
            onKeyDown={e => {
              if (composing.current || e.nativeEvent.isComposing || e.nativeEvent.keyCode === 229 || compositionEndTurn.current !== null) {
                if (e.key === 'Enter') candidate.current = true;
                e.stopPropagation(); return;
              }
              if (e.key === 'Enter') {
                e.preventDefault(); if (!candidate.current && !e.repeat) run((listOpen && suggestions[highlight]) || query);
              } else if (suggestions.length && ['ArrowDown','ArrowUp'].includes(e.key)) {
                e.preventDefault(); setEditing(true); setFilters(false); setInvalid(false);
                setHighlight(i => e.key === 'ArrowDown' ? (i+1)%suggestions.length : (i<=0 ? suggestions.length-1 : i-1));
              }
            }}/>
          {control('options',Filter20Regular,e => {e.stopPropagation();setEditing(true);setFilters(!filters);setPicking(false);setInvalid(false);setHighlight(-1);},
            {disabled:!ready,'aria-expanded':filters,'data-in-use':hasDraft || include})}
          {editing && !filters && control('search_button',Search20Regular,() => run(query))}
          {!editing && embedded && active && control('search_clear',Dismiss20Regular,e=>{e.stopPropagation();leave();})}
        </div>
        {editing && !scopeOpen && <div className={'search-flyout'+(filters?' filter-flyout':'')}>
          {filters ? <><SearchFilters {...{t,real:embedded,shown,setShown,draft,setDraft,include,setInclude,scope,setScope,picking,setPicking}}
            error={invalid} clearError={()=>setInvalid(false)} run={()=>run(query)} reset={()=>{clear();setInvalid(false);}}/>
            {embedded&&!picking&&<SavedSearches {...{t,query,draft,scope,include}} load={p=>{
              const criteria=p&&compileFilters(p.draft);
              if(!criteria || !submit(p.query,criteria,p)){setInvalid('invalidFilters');return;}
              setScope(p.scope);setInclude(p.include);setDraft(p.draft);
              setShown([...new Set([...initialFields,...filterFields.filter(([id])=>[id,id+'Min',id+'End'].some(k=>p.draft[k])).map(([id])=>id)])]);
              input.current?.focus();collapse();
            }}/>}</> :
            <><p id="search-body-note" className="filter-note">{t(include || draft.body?.trim()?'search_body':'bodyHint')}</p>
            {invalid && <p role="alert">{t(invalid)}</p>}
            {listOpen && <><div className="suggestion-heading">{label}</div><div role="listbox" id="query-suggestions" aria-label={label}>
              {suggestions.map((value,i) => <div key={value} id={'query-option-'+i} role="option" aria-selected={i===highlight}
                onPointerDown={e => e.preventDefault()} onClick={() => run(value)}>
                {history.length ? <Clock20Regular/> : <Search20Regular/>}<span>{value}</span></div>)}
            </div></>}</>}
        </div>}
      </div>
    </div>
  </header>;
}
