import { useRef } from 'react';
import { Menu, MenuDivider, MenuItem, MenuList, MenuTrigger } from '@fluentui/react-components';
import {MenuPopover} from './MenuSurface.jsx';
import { Beaker20Regular, ChevronDown16Regular, DocumentArrowRight20Regular, FolderOpen20Regular } from '@fluentui/react-icons';
import { source } from './mailbox.mjs';

export function MailboxMenu({t, onAction, identity = false, className = ''}) {
  const trigger = useRef(null);
  const choose = action => onAction({action, trigger:trigger.current});
  const name = identity ? 'Northline Studio' : source;
  const label = name + ' · ' + t('mailboxActions');
  return <Menu positioning="below-start">
    <MenuTrigger disableButtonEnhancement>
      <button ref={trigger} className={'mailbox-menu ' + className} type="button" aria-label={label} data-hint={t('mailboxActions')}>
        {identity && <span className="collection-mark" aria-hidden="true">N<span>/</span></span>}
        <span className="mailbox-name"><b>{name}</b>{identity && <small>{source}</small>}</span>
        <ChevronDown16Regular className="mailbox-chevron"/>
      </button>
    </MenuTrigger>
    <MenuPopover style={{minWidth:184}}><MenuList aria-label={label}>
      <MenuItem icon={<FolderOpen20Regular/>} onClick={() => choose('open')}>{t('open')}</MenuItem>
      <MenuItem icon={<DocumentArrowRight20Regular/>} onClick={() => choose('convert')}>{t('convertToPst')}</MenuItem>
      <MenuDivider/>
      <MenuItem icon={<Beaker20Regular/>} onClick={() => choose('scenarios')}>{t('scenarios')}</MenuItem>
    </MenuList></MenuPopover>
  </Menu>;
}
