import {readFile,readdir} from 'node:fs/promises';
import {join} from 'node:path';

const read=path=>readFile(path,'utf8');
const iconLicense='../../licenses/fluent-system-icons-2.0.347-LICENSE.txt';

// Use the production outputs, not every package (including test tools) in the lockfile.
export async function desktopNotices(meta,sdk) {
  const direct=JSON.parse(await read('package.json')).dependencies;
  const lock=JSON.parse(await read('package-lock.json')).packages;
  const roots=new Set(Object.keys(direct).map(name=>'node_modules/'+name));
  roots.add('node_modules/esbuild'); // Its bootstrap helpers are emitted into the JS.
  for(const output of Object.values(meta.outputs)){
    for(const [path,contribution] of Object.entries(output.inputs)){
      const root=path.match(/^(.*node_modules\/(?:@[^/]+\/)?[^/]+)\//)?.[1];
      if(root && contribution.bytesInOutput>0)roots.add(root);
    }
  }
  const packages=new Map();
  for(const root of [...roots].sort()){
    const {name,version,license}=JSON.parse(await read(join(root,'package.json')));
    if(lock[root]?.version!==version || !['MIT','BSD-2-Clause'].includes(license))
      throw new Error('Review the bundled license before distributing '+name+' '+version);
    const files=(await readdir(root)).sort().filter(f=>/^(?:licen[cs]e|copying|notice|third[-_ ]party[-_ ]notices?)(?:\.(?:md|txt))?$/i.test(f));
    const upstream=await Promise.all(files.map(f=>read(join(root,f))));
    // The published icons archive lacks LICENSE; this is the copy from its exact gitHead.
    if(!files.some(f=>/^(?:licen[cs]e|copying)\b/i.test(f))){
      if(name==='@fluentui/react-icons' && version==='2.0.347')upstream.unshift(await read(iconLicense));
      else throw new Error('Missing license text: '+name+' '+version);
    }
    const label=name+' '+version+' · '+license, terms=upstream.join('\n\n');
    if(packages.has(label) && packages.get(label).terms!==terms)throw new Error('Conflicting notices: '+label);
    packages.set(label,{name,label,terms});
  }
  const sdkVersion=(await read(join(sdk,'Microsoft.Web.WebView2.nuspec'))).match(/<version>([^<]+)<\/version>/)?.[1];
  if(sdkVersion!=='1.0.4370.26')throw new Error('Review the WebView2 SDK terms for '+sdkVersion);
  const entries=[
    ...[...packages.values()].sort((a,b)=>a.label.localeCompare(b.label,'en')),
    {label:'Microsoft.Web.WebView2 '+sdkVersion+' · SDK loader · BSD-3-Clause',terms:
      (await read(join(sdk,'LICENSE.txt')))+'\n\n'+(await read(join(sdk,'NOTICE.txt')))},
    {label:'HTML named character references',terms:await read('../../licenses/html-character-data-NOTICES.txt')},
  ];
  return entries;
}
