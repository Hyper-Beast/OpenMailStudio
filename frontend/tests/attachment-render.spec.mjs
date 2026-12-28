import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {fileURLToPath} from 'node:url';
import {translate} from '../src/locale.mjs';

test('open a resolved embedded email without a file suffix, keep unavailable items disabled',async({page})=>{
  const t=translate('zh-Hans');
  const bundle=await build({stdin:{contents:`import React from 'react';import {createRoot} from 'react-dom/client';
    import {Letter} from './src/Letter.jsx';import {translate} from './src/locale.mjs';
    import {WorkspaceHints} from './src/WorkspaceHints.jsx';
    import {FluentProvider,webLightTheme} from '@fluentui/react-components';
    window.actions=[];
    createRoot(document.getElementById('root')).render(<FluentProvider theme={webLightTheme}><WorkspaceHints/><Letter item={{id:1,person:'Synthetic sender',subject:'Synthetic subject'}} t={translate('zh-Hans')} lang="zh-Hans"
      files={[{id:7,name:'Synthetic attached email',size:'214 KB',kind:'message',available:true},
        {id:8,name:'Missing email',kind:'message',available:false}]}
      onFileAction={(...args)=>window.actions.push(args)}/></FluentProvider>);`,resolveDir:fileURLToPath(new URL('../',import.meta.url)),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.setContent('<div id="root"></div>');
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  const attachment=page.getByRole('button',{name:'Synthetic attached email',exact:true});
  await expect(page.locator('body [title]')).toHaveCount(0);
  await attachment.hover();
  const tip=page.getByRole('tooltip');
  await expect(tip).toHaveText(t('attachmentOpenHint')+' · Synthetic attached email');
  await expect(tip).toBeInViewport();
  await page.keyboard.press('Escape');
  await expect(tip).toHaveCount(0);
  await expect(attachment).toContainText(t('embeddedMessage'));
  await attachment.dblclick();await attachment.press('Enter');
  await page.getByRole('button',{name:'Missing email',exact:true}).dblclick();
  expect(await page.evaluate(()=>window.actions.map(([op,f])=>[op,f.id]))).toEqual([['open_attachment',7],['open_attachment',7]]);
  const one=page.getByRole('menuitem',{name:t('attachmentSaveAs'),exact:true});
  await attachment.press('Shift+F10');
  await expect(one).toBeFocused();
  await page.keyboard.press('Escape');
  await expect(attachment).toBeFocused();
  await page.locator('.file-more').first().click();
  await one.click();
  await page.locator('.file-main').last().click({button:'right'});
  await expect(one).toBeDisabled();
  await page.getByRole('menuitem',{name:t('attachmentSaveAll'),exact:true}).click();
  expect(await page.evaluate(()=>window.actions.slice(2).map(([op,f])=>[op,f.id]))).toEqual([['save_attachment',7],['save_all',8]]);
});
