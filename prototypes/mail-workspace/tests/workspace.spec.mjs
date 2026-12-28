import { expect, test } from '@playwright/test';
import { languages, names, translate } from '../src/locale.mjs';
import { items, stateText } from '../src/mailbox.mjs';

const url = new URL('../dist/index.html', import.meta.url).href;
const t = translate('en');
const btn = (page, key) => page.getByRole('button', { name: t(key), exact: true });
const row = (page, id) => page.locator('[id="row-' + id + '"]');
const folder = (page, id) => page.locator('[data-folder="' + id + '"]');
const input = page => page.getByRole('combobox', {name:t('search_prompt')});
const h1 = page => page.getByRole('heading', {level:1});
const list = page => page.locator('.listing').getByRole('listbox');
const progress = page => page.locator('.search-progress [role=status]');
const mailbox = page => page.getByRole('button', {name:new RegExp(t('mailboxActions'))});
const itemAction = (page, key) => page.getByRole('menuitem', {name:t(key), exact:true});
async function mailboxAction(page, key) {
  await mailbox(page).click();
  await itemAction(page, key).click();
}
async function query(page, value) {
  await input(page).fill(value);
  await input(page).press('Enter');
}
async function dialogAction(page, menu, action) {
  await mailboxAction(page, menu);
  await btn(page.getByRole('dialog'), action).click();
}
test.beforeEach(async ({page, context}) => {
  await context.setOffline(true);
  await page.goto(url);
  await expect(h1(page)).toHaveText(items.get('inbox:0').subject);
});

test('folder and search views restore their original message and virtual scroll offset', async ({page}) => {
  await list(page).press('End');
  await expect(row(page, 'inbox:147')).toHaveAttribute('aria-selected', 'true');
  const top = await list(page).evaluate(el => el.scrollTop);
  expect(top).toBeGreaterThan(1000);
  expect(await list(page).getByRole('option').count()).toBeLessThan(25);
  await folder(page, 'archive').click();
  await folder(page, 'inbox').click();
  await expect(h1(page)).toHaveText(items.get('inbox:147').subject);
  expect(await list(page).evaluate(el => el.scrollTop)).toBe(top);
  await query(page, 'example.invalid');
  await expect(list(page).getByRole('option').first()).toBeVisible();
  await btn(page, 'search_cancel').click();
  await expect(progress(page)).toContainText(t('search_canceled'));
  const snapshot = await progress(page).innerText();
  await list(page).press('ArrowDown');
  await expect(h1(page)).toHaveText(items.get('inbox:1').subject);
  await page.clock.install();
  await page.clock.runFor(2500);
  expect(await progress(page).innerText()).toBe(snapshot);
  await btn(page, 'search_clear').click();
  await expect(h1(page)).toHaveText(items.get('inbox:147').subject);
  expect(await list(page).evaluate(el => el.scrollTop)).toBe(top);
});

test('a replacement query drops older results; emptying the search box restores the folder', async ({page}) => {
  await input(page).click();
  await page.getByRole('button',{name:new RegExp(t('searchScope'))}).click();
  await page.getByRole('menuitemradio',{name:t('allFolders'),exact:true}).click();
  await query(page, 'example.invalid');
  await expect(list(page).getByRole('option').first()).toBeVisible();
  await query(page, '排印');
  await expect(progress(page)).toContainText(t('search_finished'));
  await expect(page.locator('.search-context')).toContainText(t('bodyExcluded'));
  await expect(list(page).getByRole('option')).toHaveCount(0);
  await input(page).click();
  await btn(page, 'options').click();
  const body=page.getByRole('checkbox',{name:t('search_body'),exact:true});
  await expect(body).not.toBeChecked();
  await body.check();
  await btn(page,'search_button').click();
  await expect(progress(page)).toContainText(t('search_finished'));
  await expect(progress(page)).toContainText(t('search_counts', 202, 2));
  await expect(progress(page)).not.toContainText(t('search_partial', 4));
  await expect(page.locator('.search-context')).toContainText(t('allFolders') + ' · ' + t('search_body'));
  await expect(row(page, 'samples:2')).toContainText(t('samples'));
  await row(page, 'samples:2').click();
  await expect(h1(page)).toHaveText(items.get('samples:2').subject);
  await input(page).click();
  await btn(page, 'options').click();
  await body.uncheck();
  await btn(page, 'search_button').click();
  await expect(progress(page)).toContainText(t('search_finished'));
  await expect(page.locator('.search-context')).toContainText(t('bodyExcluded'));
  await expect(list(page).getByRole('option')).toHaveCount(0);
  await input(page).fill('');
  await expect(h1(page)).toHaveText(items.get('inbox:0').subject);
  await expect(progress(page)).toHaveCount(0);
});

test('IME candidate acceptance and dismissal leave search unsubmitted', async ({page}) => {
  const box = input(page);
  await box.fill('现场');
  const compose = async (order, key) => box.evaluate((el, {order, key}) => {
    el.dispatchEvent(new CompositionEvent('compositionstart', {bubbles:true}));
    const end = () => el.dispatchEvent(new CompositionEvent('compositionend', {bubbles:true, data:el.value}));
    if (order === 'end-first') end();
    el.dispatchEvent(new KeyboardEvent('keydown', {key, bubbles:true, cancelable:true}));
    if (order !== 'end-first') end();
    el.dispatchEvent(new KeyboardEvent('keyup', {key, bubbles:true}));
  }, {order, key});
  for (const order of ['key-first','end-first']) {
    await compose(order, 'Enter');
    await expect(progress(page)).toHaveCount(0);
  }
  await compose('key-first', 'Escape');
  await expect(box).toHaveValue('现场');
  await box.press('Enter');
  await expect(progress(page)).toBeVisible();
});

test('advanced search picker keeps its form open on Escape and Enter',async({page})=>{
  await btn(page,'options').click();
  const form=page.locator('.advanced-search'),scope=form.locator('select').first();
  await expect(scope).toHaveCSS('appearance','base-select');
  await scope.click();
  await expect(scope.locator('option:checked')).toHaveCount(1);
  await page.keyboard.press('Escape');
  await expect(form).toBeVisible();
  await scope.click();await page.keyboard.press('End');await page.keyboard.press('Enter');
  await expect(scope).toHaveValue('subfolders');
  await expect(form).toBeVisible();
  await expect(progress(page)).toHaveCount(0);
});

test('focused search overlays the workspace, selects scope and recalls only submitted queries', async ({page}) => {
  const box = input(page), search = page.getByRole('search');
  const suggestions = search.getByRole('listbox');
  await folder(page,'projects').click();
  const listBefore = await list(page).boundingBox();
  await box.click();
  await expect(suggestions).toHaveAccessibleName(t('suggestedSearches'));
  expect((await list(page).boundingBox()).y).toBe(listBefore.y);
  const scopeButton = search.getByRole('button',{name:new RegExp(t('searchScope'))});
  await scopeButton.click();
  const menu = page.getByRole('menu',{name:t('searchScope')});
  await expect(menu.getByRole('menuitemradio')).toHaveText(['All folders','Current folder','Current folder and subfolders']);
  await expect(menu.getByRole('menuitemradio',{checked:true})).toHaveText(t('currentFolder'));
  await box.press('Escape');
  await query(page,'example.invalid');
  await expect(progress(page)).toContainText(t('search_counts',3,3));
  await btn(page,'search_clear').click();
  await box.click();
  await scopeButton.click();
  await menu.getByRole('menuitemradio',{name:t('subfolders')}).click();
  await query(page,'example.invalid');
  await expect(progress(page)).toContainText(t('search_counts',15,15));
  await expect(page.locator('.search-context')).toContainText(t('projects')+' + '+t('subfolders'));
  await btn(page,'search_clear').click(); await box.focus();
  await expect(suggestions).toHaveAccessibleName(t('recentSearches'));
  await box.press('ArrowDown'); await box.press('Enter');
  await expect(progress(page)).toContainText(t('search_counts',15,15));
  await expect(box).toBeFocused(); await box.press('Escape');
  await expect(progress(page)).toHaveCount(0);
  await box.click(); await box.press('Escape');
  await expect(box).toHaveValue(''); await expect(suggestions).toHaveCount(0);
  await box.click(); await folder(page,'inbox').click();
  await expect(search).toHaveAttribute('data-editing','false');
});

test('reader windows retain identity, relabel live, and close when the mailbox reopens', async ({page}) => {
  const pending = page.waitForEvent('popup');
  await row(page, 'inbox:1').dblclick();
  const reader = await pending;
  await row(page, 'inbox:2').click();
  await expect(h1(reader)).toHaveText(items.get('inbox:1').subject);
  await expect(h1(page)).toHaveText(items.get('inbox:2').subject);
  async function selectLanguage(lang) {
    const current = await page.locator('html').getAttribute('lang');
    await page.locator('.rail-preferences').getByRole('button',{name:translate(current)('language'),exact:true}).click();
    await expect(page.getByRole('menuitemradio',{checked:true})).toHaveText(names[languages.indexOf(current)]);
    await page.getByRole('menuitemradio',{name:names[languages.indexOf(lang)],exact:true}).click();
  }
  for (const lang of languages) {
    await selectLanguage(lang);
    await expect(reader.locator('html')).toHaveAttribute('lang', lang);
    await expect(reader.getByRole('term').first()).toHaveText(translate(lang)('viewer_to'));
    await expect(h1(page)).toHaveText(items.get('inbox:2').subject);
  }
  await selectLanguage('en');
  await dialogAction(page, 'open', 'open');
  await expect.poll(() => reader.isClosed()).toBe(true);
  await expect(h1(page)).toHaveText(items.get('inbox:0').subject);
});

test('Enter opens at most four distinct readers; a closed window releases its slot', async ({page, context}) => {
  await list(page).focus();
  const readers = [];
  for (let i = 0; i < 4; ++i) {
    const pending = page.waitForEvent('popup');
    await list(page).press('Enter');
    const child = await pending;
    await expect(h1(child)).toHaveText(items.get('inbox:' + i).subject);
    readers.push(child);
    await list(page).press('ArrowDown');
  }
  await list(page).press('Enter');
  await expect(page.getByRole('alert')).toHaveText(t('windowError'));
  expect(context.pages()).toHaveLength(5);
  await readers[0].close();
  const pending = page.waitForEvent('popup');
  await list(page).press('Enter');
  await expect(h1(await pending)).toHaveText(items.get('inbox:4').subject);
  await dialogAction(page, 'scenarios', 'changed');
  await expect.poll(() => context.pages().length).toBe(1);
});

test('plain body text supports mouse selection and the keyboard copy event', async ({page}) => {
  // Do not read or write the user's clipboard.
  await page.evaluate(() => document.addEventListener('copy', event => {
    event.preventDefault();
    document.body.dataset.copiedSelection = getSelection().toString();
  }, {once:true}));
  const greeting = page.locator('.body-text p').first();
  await greeting.dblclick({position:{x:14,y:10}});
  await page.keyboard.press('Control+c');
  await expect(page.locator('body')).toHaveAttribute('data-copied-selection', /Hello/);
});

test('mailbox and message actions retain the light workspace and reader offline', async ({page}) => {
  await page.evaluate(()=>localStorage.setItem('ost2pst.ui0.theme','dark'));
  await page.emulateMedia({colorScheme:'dark'});
  await page.reload();
  await expect(page.locator('html')).toHaveCSS('color-scheme',/^(only light|light only)$/);
  const preferences = page.locator('.rail-preferences');
  await expect(btn(preferences,'language').locator('svg')).toBeVisible();
  await expect(preferences.getByRole('button')).toHaveCount(1);
  const msg = btn(page.locator('.letter-top'),'saveMailUnavailable');
  await expect(msg).toBeDisabled();
  await msg.hover();
  await expect(page.getByRole('tooltip')).toHaveText(t('saveMailUnavailable'));
  // A visible hint must not cover the subject.
  expect(await h1(page).evaluate(el => {
    const r = el.getBoundingClientRect(); return el.contains(document.elementFromPoint(r.x+5,r.y+5));
  })).toBe(true);
  await page.mouse.move(0,0);
  await msg.focus();
  await expect(page.getByRole('tooltip')).toHaveText(t('saveMailUnavailable'));
  await mailbox(page).press('Enter');
  await expect(itemAction(page,'open')).toBeFocused();
  await page.keyboard.press('Escape');
  await expect(mailbox(page)).toBeFocused();
  const searchBounds = await page.locator('.masthead').boundingBox();
  expect((await list(page).boundingBox()).y).toBeCloseTo(searchBounds.y + searchBounds.height);
  const pending = page.waitForEvent('popup');
  await row(page,'inbox:1').dblclick();
  const reader = await pending;
  await expect(reader.locator('html')).toHaveCSS('color-scheme',/^(only light|light only)$/);
  await btn(reader,'saveMailUnavailable').hover();
  await expect(reader.getByRole('tooltip')).toHaveText(t('saveMailUnavailable'));
  await expect(h1(reader)).toHaveText(items.get('inbox:1').subject);
  await expect(h1(page)).toHaveText(items.get('inbox:1').subject);
});

test('fault scenarios clear the session; canceling a reopen does not resurrect old mail', async ({page}) => {
  for (const [action, message] of [['changed','viewer_source_changed'], ['exited','viewer_worker_failed'], ['viewer_close_mailbox','sampleHint']]) {
    await dialogAction(page, 'scenarios', action);
    await expect(page.locator('main')).toContainText(t(message));
    await expect(input(page)).toBeDisabled();
    await expect(mailbox(page)).toHaveCount(0);
    await btn(page.locator('main'), 'open').click();
    await btn(page.locator('main'), 'viewer_cancel').click();
    await expect(page.locator('main')).toContainText(t('sampleHint'));
    await expect(h1(page)).toHaveCount(0);
    await btn(page.locator('main'), 'open').click();
    await expect(h1(page)).toHaveText(items.get('inbox:0').subject);
  }
});

test('calendar and contact records are independent of mail; returning restores the mailbox', async ({page}) => {
  const rail = page.getByRole('navigation', {name:t('modules')});
  await list(page).press('End');
  await expect(row(page, 'inbox:147')).toHaveAttribute('aria-selected','true');
  const top = await list(page).evaluate(el => el.scrollTop);
  const opened = page.waitForEvent('popup');
  await list(page).press('Enter');
  const reader = await opened;
  await btn(rail, 'calendar').click();
  await expect(input(page)).toHaveCount(0);
  await expect(btn(page,'saveMailUnavailable')).toHaveCount(0);
  await mailboxAction(page,'convertToPst');
  await page.getByRole('dialog').press('Escape');
  await page.getByRole('button', {name:/November proof review/}).click();
  const event = page.getByRole('dialog',{name:'November proof review'});
  await expect(event).toContainText('Northline Studio · Room 2');
  await expect(event).toContainText('UTC');
  await event.press('Escape');
  await btn(rail, 'contacts').click();
  await expect(btn(page,'saveMailUnavailable')).toHaveCount(0);
  await mailboxAction(page,'open');
  await page.getByRole('dialog').press('Escape');
  await page.getByRole('button', {name:/Mira Lin/}).click();
  await expect(h1(page)).toHaveText('Mira Lin');
  await expect(page.locator('.record-sheet')).toContainText('mira.lin@example.invalid');
  await btn(rail, 'calendar').click();
  await expect(page.locator('.day-track')).toHaveCount(5);
  await btn(rail, 'mail').click();
  await expect(h1(page)).toHaveText(items.get('inbox:147').subject);
  await expect(h1(reader)).toHaveText(items.get('inbox:147').subject);
  expect(await list(page).evaluate(el => el.scrollTop)).toBe(top);
});

test('dated occurrences occupy their actual slots and contacts stay in their local folders', async ({page}) => {
  const rail = page.getByRole('navigation', {name:t('modules')});
  await btn(rail,'calendar').click();
  const tuesday = page.locator('.day-track').nth(1);
  const walk = tuesday.getByRole('button',{name:/Field walk/});
  const slot = await walk.boundingBox(), track = await tuesday.boundingBox();
  expect((slot.y - track.y)/track.height*24).toBeCloseTo(9.5);
  expect(slot.height/track.height*24).toBeCloseTo(0.75);
  await page.getByRole('button',{name:'Next · Work week',exact:true}).click();
  await expect(page.locator('.calendar-event')).toHaveCount(0);
  await page.getByRole('button',{name:'Previous · Work week',exact:true}).click();
  await btn(page,'week').click();
  await expect(page.locator('.day-track')).toHaveCount(7);
  await page.locator('.mini-month').getByRole('button',{name:'Friday, November 27, 2026',exact:true}).click();
  await btn(page,'day').click();
  await expect(page.locator('.day-track')).toHaveCount(1);
  await expect(page.locator('.calendar-event')).toHaveText(/Photo edit/);
  await btn(rail,'contacts').click();
  const folders = page.locator('.contacts-nav');
  await btn(folders,'pier').click();
  await expect(h1(page)).toHaveText('Eli Park');
  await page.getByRole('searchbox').fill('Mira');
  await expect(h1(page)).toHaveCount(0);
  await expect(page.getByRole('status')).toHaveText(t('search_no_matches'));
  await btn(folders,'archive').click();
  await expect(page.getByRole('status')).toHaveText(t('noContacts'));
  await btn(folders,'yourContacts').click();
  await page.getByRole('searchbox').fill('MIRA.LIN@');
  await expect(h1(page)).toHaveText('Mira Lin');
});

test('empty folder, seven preview states and source-only conversion handoff', async ({page}) => {
  await folder(page, 'empty').click();
  await expect(list(page)).toContainText(t('viewer_empty_folder'));
  await expect(btn(page,'saveMailUnavailable')).toHaveCount(0);
  await folder(page, 'samples').click();
  for (let i = 0; i < 7; i++) {
    const item = items.get('samples:' + i);
    await row(page, item.id).click();
    await expect(h1(page)).toHaveText(item.subject);
    await expect(page.locator('article .notice')).toHaveText(t(stateText[item.state]));
  }
  await mailboxAction(page,'convertToPst');
  const dialog = page.getByRole('dialog');
  await expect(dialog.locator('dd')).toHaveText(['Northline.ost', t('noTarget')]);
  await expect(dialog).toContainText(t('handoff'));
  await dialog.press('Escape');
  await expect(mailbox(page)).toBeFocused();
  await expect(h1(page)).toHaveText(items.get('samples:6').subject);
});

test('keyboard and pointer resizing; pane focus works after collapsing the active branch', async ({page}) => {
  const divider = page.getByRole('separator').first();
  const width = Number(await divider.getAttribute('aria-valuenow'));
  await divider.press('ArrowRight');
  await expect(divider).toHaveAttribute('aria-valuenow', String(width + 16));
  const {x, y} = await divider.boundingBox();
  await page.mouse.move(x + 2, y + 120); await page.mouse.down();
  await page.mouse.move(x + 32, y + 120); await page.mouse.up();
  await expect(divider).toHaveAttribute('aria-valuenow', String(width + 46));
  await folder(page, 'pier').click();
  await page.locator('.disclosure').click();
  await list(page).focus();
  await page.keyboard.press('Shift+F6');
  await expect(page.locator('.navigation :focus')).toHaveCount(1);
  await page.keyboard.press('F6'); await expect(list(page)).toBeFocused();
  await page.keyboard.press('F6'); await expect(page.locator('.reading')).toBeFocused();
});

test('resting search shares the list edges while both dividers move, including compact desktop', async ({page}) => {
  for (const w of [1280,860]) {
    await page.setViewportSize({width:w,height:780});
    await expect.poll(async () => (await page.locator('.reading').boundingBox()).width).toBeGreaterThanOrEqual(256);
    const bounds = async () => {
      const [search,nav,middle,reader] = await Promise.all(
        ['.searchbox','.navigation','.listing','.reading'].map(sel => page.locator(sel).boundingBox()));
      expect(search.x).toBe(middle.x); expect(search.width).toBe(middle.width);
      return [nav.width,middle.width,reader.width];
    };
    const [nav,listWidth,reader] = await bounds();
    const dividers = page.getByRole('separator');
    await dividers.nth(0).press('ArrowLeft');
    expect(await bounds()).toEqual([nav-16,listWidth+16,reader]);
    const r = await dividers.nth(1).boundingBox();
    await page.mouse.move(r.x+2,r.y+80); await page.mouse.down();
    await page.mouse.move(r.x-22,r.y+80); await page.mouse.up();
    expect(await bounds()).toEqual([nav-16,listWidth-8,reader+24]);
  }
  await page.setViewportSize({width:390,height:780});
  const search = await page.locator('.searchbox').boundingBox(), middle = await list(page).boundingBox();
  expect(search.x).toBe(middle.x); expect(search.width).toBe(middle.width);
  await input(page).click(); await expect(input(page)).toBeFocused();
  expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBe(390);
});

test('narrow viewport with forced colors supports keyboard reading and return to list', async ({page}) => {
  await page.setViewportSize({width:390, height:780});
  await page.emulateMedia({forcedColors:'active'});
  await expect(list(page)).toBeVisible();
  await row(page, 'inbox:1').click();
  await expect(h1(page)).toBeVisible();
  await expect(h1(page)).toHaveText(items.get('inbox:1').subject);
  await expect(page.locator('.reading')).toBeFocused();
  await page.keyboard.press('Shift+F6'); await expect(list(page)).toBeFocused();
  await expect(row(page, 'inbox:1')).toHaveAttribute('aria-selected', 'true');
  await btn(page.locator('.pane-switch'),'folders').click();
  for (const view of ['mail','calendar','contacts']) {
    if (view !== 'mail') await btn(page.locator('.view-links'),view).click();
    await mailboxAction(page,'convertToPst');
    await expect(page.getByRole('dialog')).toContainText('Northline.ost');
    await page.keyboard.press('Escape');
    expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBe(390);
  }
});
