import {ArrowUpRight20Regular} from '@fluentui/react-icons';

export function PopoutButton({label,onClick}){
  return <button type="button" className="icon-button" title={label} aria-label={label} onClick={onClick}>
    <ArrowUpRight20Regular aria-hidden="true"/>
  </button>;
}
