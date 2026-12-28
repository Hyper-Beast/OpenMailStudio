import { defineConfig } from '@playwright/test';

export default defineConfig({
  testDir: './tests',
  testMatch: '**/*.spec.mjs',
  use: {
    browserName: 'chromium',
    channel: process.env.UI0_BROWSER_CHANNEL || (process.platform === 'win32' ? 'msedge' : 'chromium'),
    locale: 'en-US',
    viewport: { width: 1360, height: 840 },
  },
});
