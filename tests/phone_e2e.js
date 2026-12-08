// End-to-end test of phone sign-in without a 3DS or a Spotify account:
//   3DS logic + LAN receiver (host build) -> type the 3DS address -> real page in
//   headless Chromium -> mocked Spotify redirect -> "Send to my 3DS" -> 3DS checks.
// Usage: node tests/phone_e2e.js [--live] [--shots DIR]
'use strict';
const { chromium, devices } = require('playwright');
const { spawn } = require('child_process');
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const readline = require('readline');

const root = path.join(__dirname, '..');
const live = process.argv.includes('--live');
const shotsIdx = process.argv.indexOf('--shots');
const shots = shotsIdx > 0 ? process.argv[shotsIdx + 1] : null;
const tmp = fs.mkdtempSync(path.join(require('os').tmpdir(), 's3ds-e2e-'));
const PORT = 8099, PAGE = `http://127.0.0.1:${PORT}/`;
let failures = 0;
const check = (ok, what) => { console.log(`${ok ? 'PASS' : 'FAIL'} ${what}`); if (!ok) failures++; };

function lineReader(proc) {
  const rl = readline.createInterface({ input: proc.stdout });
  const queue = [], waiters = [];
  rl.on('line', (l) => { const w = waiters.shift(); if (w) w(l); else queue.push(l); });
  return () => new Promise((res) => { const l = queue.shift(); if (l !== undefined) res(l); else waiters.push(res); });
}

(async () => {
  const server = spawn('python3', ['-m', 'http.server', String(PORT), '--bind', '127.0.0.1', '--directory', path.join(root, 'web')],
                       { stdio: 'ignore' });
  const env = Object.assign({}, process.env, { S3DS_DATA: path.join(tmp, 'data') });
  const host = spawn(path.join(root, 'build-host/host_tests'), ['--phone-e2e', PAGE].concat(live ? ['--live'] : []),
                     { env, stdio: ['pipe', 'pipe', 'inherit'] });
  const next = lineReader(host);
  const startUrl = (await next()).replace(/^START /, '');
  const state = (await next()).replace(/^STATE /, '');
  const frag = new URLSearchParams(startUrl.split('#')[1]);
  const challenge = frag.get('c'), lanHost = frag.get('h');
  const lanPort = parseInt((lanHost || '').slice(8), 16);
  const lanBase = 'http://127.0.0.1' + (lanPort === 80 ? '' : ':' + lanPort);
  const lanResult = async () => { host.stdin.write('lan\n'); return next(); };
  await new Promise((r) => setTimeout(r, 600));   // let the HTTP server start

  const browser = await chromium.launch();
  const context = await browser.newContext(devices['iPhone 13']);
  const page = await context.newPage();
  const consoleErrors = [];
  page.on('console', (m) => { if (m.type() === 'error') consoleErrors.push(m.text()); });
  page.on('pageerror', (e) => consoleErrors.push(String(e)));

  // Landing page (opened directly)
  await page.goto(PAGE);
  check(await page.isVisible('#view-landing'), 'landing view when opened directly');
  if (shots) await page.screenshot({ path: path.join(shots, 'phone-1-landing.png'), fullPage: true });

  // Typing the 3DS's address leads to the start page (no QR code anywhere).
  check(/^[0-9a-f]{12}$/.test(lanHost || ''), '3DS start link carries its LAN address (h=)');
  await page.goto(lanBase + '/');
  check(await page.isVisible('#view-start') && await page.isVisible('#ask-id'), 'typing the 3DS address opens the sign-in page');
  check(page.url() === PAGE, 'challenge removed from the address bar');
  check(await page.textContent('#redirect-uri') === PAGE, 'guide shows the redirect URI');
  check(await page.locator('canvas').count() === 0, 'no QR codes on the page');
  if (shots) await page.screenshot({ path: path.join(shots, 'phone-2-start.png'), fullPage: true });

  await page.fill('#client-id', 'not a client id');
  await page.click('#continue');
  check(await page.getAttribute('#id-hint', 'class') === 'hint bad', 'invalid Client ID is rejected');

  // Mock Spotify's authorize endpoint: capture the request and redirect back with a fake code.
  const clientId = crypto.randomBytes(16).toString('hex');
  const fakeCode = 'AQ' + crypto.randomBytes(255).toString('base64url');
  let authUrl = null;
  await context.route('https://accounts.spotify.com/**', (route) => {
    authUrl = new URL(route.request().url());
    route.fulfill({ status: 302, headers: { location: `${PAGE}?code=${fakeCode}&state=${authUrl.searchParams.get('state')}` } });
  });
  await page.fill('#client-id', clientId);
  await page.click('#continue');
  await page.waitForSelector('#view-ready:not([hidden])');
  const p = authUrl ? authUrl.searchParams : new URLSearchParams();
  check(authUrl && authUrl.pathname === '/authorize', 'sent to Spotify /authorize');
  check(p.get('client_id') === clientId && p.get('response_type') === 'code', 'client_id and response_type');
  check(p.get('redirect_uri') === PAGE, 'redirect_uri is the page address');
  check(p.get('code_challenge') === challenge && p.get('code_challenge_method') === 'S256', 'PKCE challenge from the 3DS (S256)');
  check(p.get('state') === state + '.' + clientId + '.' + lanHost, 'state from the 3DS (+ Client ID and 3DS address)');
  check((p.get('scope') || '').includes('user-modify-playback-state'), 'playback scopes requested');
  check(!page.url().includes('code='), 'code removed from the address bar');
  check(await page.isVisible('#send-wifi') && await page.locator('canvas').count() === 0, 'one "Send to my 3DS" button, no QR codes');
  if (shots) await page.screenshot({ path: path.join(shots, 'phone-3-ready.png'), fullPage: true });

  await page.click('#send-wifi');
  await page.waitForURL(/\/c\?/, { timeout: 10000 }).catch(() => {});
  check(page.url().startsWith(lanBase + '/c?'), 'phone opens the 3DS address with the login');
  check((await page.textContent('body')).includes('Sent to your 3DS'), 'the 3DS answers "Sent to your 3DS"');
  if (shots) await page.screenshot({ path: path.join(shots, 'phone-4-sent.png'), fullPage: true });
  let lr = await lanResult();
  check(lr.startsWith('LAN OK') && lr.includes(`cid=${clientId}`) && lr.includes(`codelen=${fakeCode.length}`),
        '3DS received the code and it passes the 3DS checks');
  await page.goBack();
  await page.waitForSelector('#view-ready:not([hidden])');
  check((await page.textContent('#send-wifi')) === 'Try again', 'going back offers to try again');

  // Spotify returns to a different browser (e.g. via the Spotify app): no sessionStorage.
  const other = await browser.newContext(devices['iPhone 13']);
  const page3 = await other.newPage();
  await page3.goto(`${PAGE}?code=${fakeCode}&state=${state}.${clientId}.${lanHost}`);
  check(await page3.isVisible('#view-ready'), 'login returning to another browser can still be sent');
  await page3.click('#send-wifi');
  await page3.waitForURL(/\/c\?/, { timeout: 10000 }).catch(() => {});
  // Same login the 3DS already took: answered with "Sent" again, not processed twice.
  check((await page3.textContent('body')).includes('Sent to your 3DS'), '... and a repeated send still shows "Sent to your 3DS"');
  lr = await lanResult();
  check(lr === 'LAN NONE', '... without the 3DS taking the code a second time');
  await other.close();

  // A link from an old Waveline build (no 3DS address): asks to update.
  const ctx5 = await browser.newContext(devices['iPhone 13']);
  const page5 = await ctx5.newPage();
  await page5.goto(`${PAGE}#v=1&c=${challenge}&s=${state}`);
  check(await page5.isVisible('#view-error') && (await page5.textContent('#error-title')).includes('Update'),
        'old start link (no address) asks to update Waveline');
  await page5.goto(`${PAGE}?code=${fakeCode}&state=${state}.${clientId}`);
  check(await page5.isVisible('#view-error') && (await page5.textContent('#error-title')).includes('Update'),
        'old callback (no address) asks to update Waveline');
  await ctx5.close();

  // 3DS unreachable (phone on another network): the browser shows an error; Back offers a retry.
  const ctx4 = await browser.newContext(devices['iPhone 13']);
  const page4 = await ctx4.newPage();
  await page4.goto(`${PAGE}?code=${fakeCode}&state=${state}.${clientId}.7f0000010001`);
  await page4.click('#send-wifi');
  await page4.waitForTimeout(800);
  await page4.goBack().catch(() => {});
  await page4.waitForSelector('#view-ready:not([hidden])', { timeout: 10000 }).catch(() => {});
  check(await page4.isVisible('#view-ready') && (await page4.textContent('#ready-intro')).includes('same Wi-Fi'),
        'unreachable 3DS: Back explains and offers a retry');
  await ctx4.close();

  if (live) {
    host.stdin.write('exchange\n');
    const r = await next();
    console.log('  ' + r);
    check(r.startsWith('EXCHANGE refused') && r.includes('err=') && !r.endsWith('err='),
          'Spotify refuses a made-up code and the 3DS shows a friendly message');
  }

  // Cancelled login
  const page2 = await context.newPage();
  await page2.goto(lanBase + '/');
  await page2.goto(`${PAGE}?error=access_denied&state=${state}`);
  check(await page2.isVisible('#view-error') && (await page2.textContent('#error-title')).includes('cancelled'), 'cancel is explained');

  check(consoleErrors.length === 0, 'no console / CSP errors' + (consoleErrors.length ? ': ' + consoleErrors.join(' | ') : ''));
  await browser.close();
  host.stdin.end();
  server.kill();
  console.log(failures ? `phone e2e: ${failures} FAILED` : 'phone e2e: all passed');
  process.exit(failures ? 1 : 0);
})().catch((e) => { console.error(e); process.exit(1); });
