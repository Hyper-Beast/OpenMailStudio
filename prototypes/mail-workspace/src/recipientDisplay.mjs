export const collapsedRecipients=20;
export function addressLabel(name='',address='') {
  return !address || !name || name===address || name.endsWith('<'+address+'>')
    ?name || address:name+' <'+address+'>';
}
export function recipientGroups(rows,expanded) {
  const groups={to:[],cc:[],bcc:[],other:[]};
  for(const {role,name,address} of expanded?rows:rows.slice(0,collapsedRecipients)) {
    groups[role].push(addressLabel(name,address));
  }
  return groups;
}
