// End-to-end test of phone sign-in without a 3DS or a Spotify account:
//   3DS logic (host build) -> start URL -> real page in headless Chromium ->
//   mocked Spotify redirect -> QR code on the page -> quirc decode -> 3DS parser.
// Usage: node tests/phone_e2e.js [--live] [--shots DIR]
'use strict';
const { chromium, devices } = require('playwright');
const { spawn, execFileSync } = require('child_process');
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
  const challenge = new URLSearchParams(startUrl.split('#')[1]).get('c');
  await new Promise((r) => setTimeout(r, 600));   // let the HTTP server start

  const browser = await chromium.launch();
  const context = await browser.newContext(devices['iPhone 13']);
  const page = await context.newPage();
  const consoleErrors = [];
  page.on('console', (m) => { if (m.type() === 'error') consoleErrors.push(m.text()); });
  page.on('pageerror', (e) => consoleErrors.push(String(e)));

  // Landing page (opened directly)
  await page.goto(PAGE);
  check(await page.isVisible('#view-landing'), 'landing view when opened without a 3DS code');
  if (shots) await page.screenshot({ path: path.join(shots, 'phone-1-landing.png'), fullPage: true });

  // Opened from the 3DS QR code
  await page.goto(startUrl);
  check(await page.isVisible('#view-start') && await page.isVisible('#ask-id'), 'start view asks for a Client ID');
  check(!page.url().includes('#'), 'challenge removed from the address bar');
  check(await page.textContent('#redirect-uri') === PAGE, 'guide shows the redirect URI');
  if (shots) await page.screenshot({ path: path.join(shots, 'phone-2-start.png'), fullPage: true });

  await page.fill('#client-id', 'not a client id');
  await page.click('#continue');
  check(await page.getAttribute('#id-hint', 'class') === 'hint bad', 'invalid Client ID is rejected');

  // Mock Spotify's authorize endpoint: capture the request and redirect back with a fake code.
  const clientId = crypto.randomBytes(16).toString('hex');
  const fakeCode = 'AQ' + crypto.randomBytes(190).toString('base64url');
  let authUrl = null;
  await context.route('https://accounts.spotify.com/**', (route) => {
    authUrl = new URL(route.request().url());
    route.fulfill({ status: 302, headers: { location: `${PAGE}?code=${fakeCode}&state=${authUrl.searchParams.get('state')}` } });
  });
  await page.fill('#client-id', clientId);
  await page.click('#continue');
  await page.waitForSelector('#view-code:not([hidden])');
  const p = authUrl ? authUrl.searchParams : new URLSearchParams();
  check(authUrl && authUrl.pathname === '/authorize', 'sent to Spotify /authorize');
  check(p.get('client_id') === clientId && p.get('response_type') === 'code', 'client_id and response_type');
  check(p.get('redirect_uri') === PAGE, 'redirect_uri is the page address');
  check(p.get('code_challenge') === challenge && p.get('code_challenge_method') === 'S256', 'PKCE challenge from the 3DS (S256)');
  check(p.get('state') === state + '.' + clientId, 'state from the 3DS (+ Client ID for cross-tab returns)');
  check((p.get('scope') || '').includes('user-modify-playback-state'), 'playback scopes requested');
  check(!page.url().includes('code='), 'code removed from the address bar');
  if (shots) await page.screenshot({ path: path.join(shots, 'phone-3-code.png'), fullPage: true });

  // Decode the QR code the way the 3DS will: grayscale + quirc, then the 3DS parser.
  const png = path.join(tmp, 'qr.png');
  await page.locator('#qr').screenshot({ path: png });
  const decode = async (args, label) => {
    const pgm = path.join(tmp, label + '.pgm');
    execFileSync('convert', [png].concat(args, ['-colorspace', 'Gray', '-depth', '8', pgm]));
    host.stdin.write(`decode ${pgm}\n`);
    return next();
  };
  const modules = await page.getAttribute('#qr', 'data-modules');
  console.log(`  QR on the phone: ${modules}x${modules} modules`);
  let r = await decode([], 'full');
  check(r.startsWith('REPLY OK') && r.includes(`cid=${clientId}`) && r.includes(`codelen=${fakeCode.length}`),
        'phone QR decodes with quirc and passes the 3DS checks');
  // Roughly what the 3DS camera sees: the code ~300 px tall in a 640x480 frame, slightly blurred.
  r = await decode(['-resize', '300x300', '-blur', '0x0.8', '-gravity', 'center', '-background', 'white', '-extent', '640x480'], 'vga');
  check(r.startsWith('REPLY OK'), 'still decodes at simulated 3DS camera resolution');

  // Spotify returns to a different browser (e.g. via the Spotify app): no sessionStorage.
  const other = await browser.newContext(devices['iPhone 13']);
  const page3 = await other.newPage();
  await page3.goto(`${PAGE}?code=${fakeCode}&state=${state}.${clientId}`);
  check(await page3.isVisible('#view-code'), 'sign-in completes when the login returns to another browser');
  await page3.locator('#qr').screenshot({ path: png });
  r = await decode([], 'other');
  check(r.startsWith('REPLY OK'), 'that code is accepted by the 3DS checks too');
  await other.close();

  if (live) {
    host.stdin.write('exchange\n');
    r = await next();
    console.log('  ' + r);
    check(r.startsWith('EXCHANGE refused') && r.includes('err=') && !r.endsWith('err='),
          'Spotify refuses a made-up code and the 3DS shows a friendly message');
  }

  // Cancelled login
  const page2 = await context.newPage();
  await page2.goto(startUrl);
  await page2.goto(`${PAGE}?error=access_denied&state=${state}`);
  check(await page2.isVisible('#view-error') && (await page2.textContent('#error-title')).includes('cancelled'), 'cancel is explained');

  check(consoleErrors.length === 0, 'no console / CSP errors' + (consoleErrors.length ? ': ' + consoleErrors.join(' | ') : ''));
  await browser.close();
  host.stdin.end();
  server.kill();
  console.log(failures ? `phone e2e: ${failures} FAILED` : 'phone e2e: all passed');
  process.exit(failures ? 1 : 0);
})().catch((e) => { console.error(e); process.exit(1); });
