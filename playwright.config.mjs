import {defineConfig} from '@playwright/test';

// Playwright 1.49's ESM loader can hang on current Node, so CI sets PW_DISABLE_TS_ESM=1.

export default defineConfig({
  testDir: 'tests',
  timeout: 90000,
  retries: 0,
  workers: 1,
  reporter: [['list'], ['html', {open: 'never', outputFolder: 'playwright-report'}]],
  use: {
    baseURL: 'http://127.0.0.1:8377',
    browserName: 'chromium',
    headless: true,
    viewport: {width: 823, height: 1142},
    deviceScaleFactor: 1,
    hasTouch: true,
    acceptDownloads: true,
    launchOptions: {
      args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'],
    },
  },
  webServer: {
    command: 'python3 -m http.server 8377 --bind 127.0.0.1 --directory build/web/site',
    url: 'http://127.0.0.1:8377/index.html',
    reuseExistingServer: true,
    timeout: 30000,
  },
});
