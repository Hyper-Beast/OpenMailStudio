import { Menu, MenuItemRadio, MenuList, MenuTrigger, Tooltip } from '@fluentui/react-components';
import {MenuPopover} from './MenuSurface.jsx';
import { Translate24Regular } from '@fluentui/react-icons';
import { languages, names } from './locale.mjs';

export function IconCommand({label, icon, disabled=false, onClick, className='', tooltipPosition, ...triggerProps}) {
  return <Tooltip content={label} relationship="label" showDelay={250} positioning={tooltipPosition}>
    <button {...triggerProps} type="button" className={'icon-command ' + className} aria-label={label}
      aria-disabled={disabled || undefined} onClick={disabled ? undefined : onClick}>
      {icon}
    </button>
  </Tooltip>;
}

export function LanguageMenu({label, lang, setLang}) {
  return <Menu positioning="after-bottom" hasCheckmarks checkedValues={{language:[lang]}}>
    <MenuTrigger disableButtonEnhancement>{props =>
      <IconCommand {...props} label={label} icon={<Translate24Regular/>}/>}
    </MenuTrigger>
    <MenuPopover><MenuList aria-label={label}>
      {languages.map((code,i) => <MenuItemRadio key={code} name="language" value={code}
        lang={code} onClick={() => setLang(code)}>{names[i]}</MenuItemRadio>)}
    </MenuList></MenuPopover>
  </Menu>;
}
