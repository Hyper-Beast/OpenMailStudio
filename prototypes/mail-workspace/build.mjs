import { build } from 'esbuild';
import { mkdir, readFile, writeFile } from 'node:fs/promises';
import {desktopNotices} from './notices.mjs';
import { fileURLToPath } from 'node:url';

process.chdir(fileURLToPath(new URL('.', import.meta.url)));
const desktop = process.argv[2] === '--desktop';
const outdir = desktop ? process.argv[3] : 'dist';
await mkdir(outdir, { recursive: true });
// About, Windows Properties and the Store package use the same release version.
const manifest=await readFile('../../store/windows/AppxManifest.xml','utf8');
const version=manifest.match(/<Identity\b[^>]*\bVersion="(\d+\.\d+\.\d+\.\d+)"/)?.[1];
if(!version || version.split('.').some(part=>Number(part)>65535))throw new Error('Invalid package version');
const displayVersion=version.replace(/\.0$/,'');
const metadata=JSON.parse(await readFile('package.json','utf8'));
if(metadata.version!==displayVersion)throw new Error('Version mismatch between package.json and AppxManifest.xml');
if(desktop) {
  const header=outdir+'/mcp-version.h';
  const content='#define OPENMAILSTUDIO_MCP_VERSION "'+displayVersion+'"\n';
  const previous=await readFile(header,'utf8').catch(()=>null);
  if(previous!==content)await writeFile(header,content);
  const numbers=version.split('.').map(Number).join(',');
  await writeFile(outdir+'/openmailstudio-version.rcinc',`1 VERSIONINFO
 FILEVERSION ${numbers}
 PRODUCTVERSION ${numbers}
 FILEFLAGSMASK 0x3fL
 FILEFLAGS 0x0L
 FILEOS 0x40004L
 FILETYPE 0x1L
BEGIN
 BLOCK "StringFileInfo"
 BEGIN
  BLOCK "040904B0"
  BEGIN
   VALUE "FileDescription", "OpenMailStudio"
   VALUE "ProductName", "OpenMailStudio"
   VALUE "FileVersion", "${version}"
   VALUE "ProductVersion", "${version}"
  END
 END
 BLOCK "VarFileInfo"
 BEGIN
  VALUE "Translation", 0x0409, 1200
 END
END
`);
}
const bundle=await build({
  absWorkingDir: process.cwd(),
  entryPoints: [desktop ? 'src/Desktop.jsx' : 'src/main.jsx'], bundle: true, minify: true, format: 'iife',
  target: 'es2022', outdir, entryNames: 'workspace', jsx: 'automatic',
  loader: { '.svg': 'dataurl', '.png': 'dataurl' },
  define: { 'process.env.NODE_ENV': '"production"', __OPENMAILSTUDIO_VERSION__:JSON.stringify(displayVersion) }, legalComments: 'inline', metafile:desktop,
  logLevel: 'info',
});
let html=await readFile('index.html','utf8');
if(desktop) {
  const thirdParty=await desktopNotices(bundle.metafile,process.argv[4]);
  thirdParty.unshift({label:'OpenMailStudio · GPL-3.0-only',terms:await readFile('../../LICENSE','utf8')});
  thirdParty.push({label:'toml++ 3.4.0',terms:await readFile('../../third_party/tomlplusplus/LICENSE','utf8')});
  // Inert local text; license content must never be parsed as markup or script.
  const escaped=JSON.stringify(thirdParty).replaceAll('&','&amp;').replaceAll('<','&lt;');
  html=html.replace('</body>',()=>'<template id="component-notices">'+escaped+'</template></body>');
  await writeFile(outdir+'/OpenMailStudio-NOTICES.txt','OpenMailStudio — Component notices\n\n'+
    thirdParty.map(e=>e.label+'\n\n'+e.terms).join('\n\n----------------------------------------\n\n'));
}
await writeFile(outdir+'/index.html',html);
