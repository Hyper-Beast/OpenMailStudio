import {SpinButton} from '@fluentui/react-components';

// Keep empty bounds distinct from a zero-byte filter and retain form validation
// while editing. Arrow clicks and the keyboard use the same numeric limits.
export function SizeField({label,value,min,max,onChange}){
  return <SpinButton aria-label={label} min={min} max={max} precision={0}
    style={{minWidth:0}} value={value===''?null:Number(value)}
    input={{type:'number',min,max,step:1,onInput:e=>onChange(e.currentTarget.value),
      // Only Fluent should step the value. HTML number inputs also step by default.
      onKeyDown:e=>{if(e.key==='ArrowUp'||e.key==='ArrowDown')e.preventDefault();}}}
    onChange={(_,data)=>{if(data.value!==undefined)onChange(String(data.value));}}/>;
}
