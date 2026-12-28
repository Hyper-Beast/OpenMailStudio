import {useCallback,useState} from 'react';
import {Dropdown,Option} from '@fluentui/react-components';
import {useOverlayBounds} from './MenuSurface.jsx';

export function ChoiceField({label,value,items,onChange,disabled}) {
  const [mount,setMount]=useState(null);
  const attach=useCallback(button=>setMount(button?.closest('dialog')||null),[]);
  const observe=useOverlayBounds();
  return <Dropdown ref={attach} aria-label={label} disabled={disabled} selectedOptions={[value]}
    value={items.find(([key])=>key===value)?.[1]??''}
    onOptionSelect={(_,data)=>{if(data.optionValue!==undefined)onChange(data.optionValue);}}
    mountNode={mount} style={{minWidth:0}}
    listbox={{ref:observe,'data-workspace-menu':'',className:'choice-panel'}}>
    {items.map(([key,text])=><Option key={key} value={key} data-choice={key}>{text}</Option>)}
  </Dropdown>;
}
