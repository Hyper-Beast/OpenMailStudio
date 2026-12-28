/** Optional upstream transport test. Install @deepseek-ai/dsh-mcp-client in build/mcp-interop. */
import {apply} from '../../build/mcp-interop/node_modules/@deepseek-ai/dsh-mcp-client/lib/index.js';
import {resolve,join} from 'node:path';
import {mkdtemp,rm,writeFile,mkdir} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {execFileSync} from 'node:child_process';
import {randomUUID} from 'node:crypto';
import assert from 'node:assert/strict';
const build=resolve(process.argv[2]);
const dir=await mkdtemp(join(tmpdir(),'DSH 中文 '));
const key=randomUUID(),sessions=[],tools=new Map();
try{
 const state=join(dir,'state');
 await mkdir(state);
 await writeFile(join(state,'deepseek.registration'),key);
 execFileSync(join(build,'tests/Release/cli_fixture_builder.exe'),[join(dir,'mail.pst'),'--center','A']);
 const ctx={root:{},logger:console,effect:fn=>sessions.push(fn()),tools:{register:t=>{tools.set(t.name,t);return ()=>tools.delete(t.name);}}};
 await apply(ctx,{serverName:'openmailstudio',transport:'stdio',command:join(build,'Release/openmailstudio-workspace.exe'),
   args:['--mcp',key],env:{OPENMAILSTUDIO_MCP_TEST_HOME:state,LOCALAPPDATA:dir},failOnStartupError:true,toolCallTimeoutMs:10000});
 assert.equal(tools.size,19);
  for(const tool of tools.values())assert.match(tool.description,/OpenMailStudio/);
 async function call(name,args){
   const def=tools.get('mcp__openmailstudio__'+name);
   const response=await def.execute(args,{signal:AbortSignal.timeout(10000)});
   return JSON.parse(response.content[0].text);
 }
 async function job(name,args){
   const first=await call(name,args);
   if(!['running','queued','cancelling'].includes(first.status))return first;
   const {jobId}=first;
   for(let i=0;i<500;i++){
     const r=await call('get_job_report',{jobId});
     if(!['running','queued','cancelling'].includes(r.status))return r;
     await new Promise(resolve=>setTimeout(resolve,10));
   }
   throw Error('timeout');
 }
 const {rows:[{source}]}=await job('find_mailboxes',{path:dir});
 const search=await job('search_messages',{sources:[source]});
 assert.equal(search.total,150);
 const {message}=search.rows[0];
 assert.ok((await job('get_message',{message,fields:['body']})).body);
 assert.equal((await job('export_messages',{messages:[message],directory:dir,requestId:'one',format:'eml'})).saved,1);
 const {jobId}=await call('export_messages',{resultId:search.resultId,directory:dir,requestId:'all',format:'eml',waitMs:0});
 await call('cancel_job',{jobId});
 await new Promise(resolve=>setTimeout(resolve,400));
 assert.equal((await call('get_job_status',{jobId})).status,'cancelled');
 console.log('DeepSeek client package: 19 tools, read, export, cancel OK');
}finally{
 for(const dispose of sessions.reverse())await dispose();
 await rm(dir,{recursive:true,force:true,maxRetries:3});
}
