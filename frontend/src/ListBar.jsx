import {Menu,MenuDivider,MenuGroup,MenuGroupHeader,MenuItemRadio,MenuList,MenuTrigger} from '@fluentui/react-components';
import {MenuPopover} from './MenuSurface.jsx';
import {ArrowDown16Regular,ArrowUp16Regular,ChevronDown16Regular} from '@fluentui/react-icons';

const fields={date:'listDate',from:'viewer_sender',to:'viewer_to',size:'listSize',subject:'viewer_subject',
  type:'listType',attachment:'viewer_attachment',flag:'listFlagStatus',importance:'listImportance'};
const filters={all:'listAll',unread:'listUnread',flagged:'listFlagged'};
const descendingFirst=new Set(['date','size','attachment','flag','importance']);
export const defaultListView={filter:'all',by:'date',descending:true};

export function ListBar({view,change,t,columns,disabled=false}) {
  const {filter,by,descending}=view;
  const order=by==='date'?['listOldest','latest']:by==='attachment'?['listWithout','listWith']:
    by==='size'?['listSmallest','listLargest']:['listAsc','listDesc'];
  const arranged=t('listBy',columns?columns[by]:t(fields[by]));
  function group(label,name,options,select) {
    return <MenuGroup><MenuGroupHeader>{t(label)}</MenuGroupHeader>
      {Object.entries(options).map(([value,key])=><MenuItemRadio name={name} value={value} key={value}
        onClick={()=>select(value)}>{columns&&name==='by'?key:t(key)}</MenuItemRadio>)}</MenuGroup>;
  }
  return <div className="list-bar" role="group" aria-label={t('listArrange')}>
    {!columns&&<div className="list-tabs">{(filter==='flagged'?['all','unread','flagged']:['all','unread']).map(f=>
      <button key={f} type="button" aria-pressed={f===filter} onClick={()=>change({...view,filter:f})}>{t(filters[f])}</button>)}</div>}
    <Menu positioning="below-end" hasCheckmarks checkedValues={{filter:[filter],by:[by],direction:[String(descending)]}}>
      <MenuTrigger disableButtonEnhancement><button className="arrange-trigger" type="button" disabled={disabled} data-hint={arranged}>
        <span>{arranged}</span><ChevronDown16Regular/></button></MenuTrigger>
      <MenuPopover className="list-bar-menu"><MenuList>
        {!columns&&<>{group('listFilter','filter',filters,f=>change({...view,filter:f}))}<MenuDivider/></>}
        {group('listArrange','by',columns||fields,b=>change({...view,by:b,descending:b===by?descending:descendingFirst.has(b)}))}<MenuDivider/>
        {group('listOrder','direction',{true:order[1],false:order[0]},d=>change({...view,descending:d==='true'}))}
      </MenuList></MenuPopover>
    </Menu>
    <button className="direction-trigger" type="button" disabled={disabled} onClick={()=>change({...view,descending:!descending})}
      data-hint={t(order[Number(!descending)])} aria-label={t(order[Number(!descending)])}>
      {descending?<ArrowDown16Regular/>:<ArrowUp16Regular/>}{columns&&t(order[Number(descending)])}</button>
  </div>;
}
