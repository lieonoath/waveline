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
  const fakeCode = 'AQ' + crypto.randomBytes(255).toString('base64url');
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

  // Decode the codes the way the 3DS will: grayscale + quirc, join the parts, then the 3DS parser.
  // `cam` approximates the 3DS outer camera: the phone screen ~220 px tall in a 640x480 frame,
  // soft focus and sensor noise.
  const png = path.join(tmp, 'qr.png');
  const CAM = ['-resize', '220x220', '-blur', '0x1.3', '-attenuate', '0.6', '+noise', 'Gaussian',
               '-gravity', 'center', '-background', '#d8d8d8', '-extent', '640x480'];
  const decodeFile = async (file, args, label) => {
    const pgm = path.join(tmp, label + '.pgm');
    execFileSync('convert', [file].concat(args, ['-colorspace', 'Gray', '-depth', '8', pgm]));
    host.stdin.write(`decode ${pgm}\n`);
    return next();
  };
  // Scans every part of the cycling code on `pg`, as the 3DS would over a few seconds: each part
  // is on screen for several camera frames, so a part gets up to 6 noisy frames (about two loops).
  const stats = { frames: 0, ok: 0 };
  const scanAll = async (pg, args, label) => {
    const n = Number(await pg.getAttribute('#qr', 'data-parts'));
    const seen = new Set();
    let last = '';
    for (let tries = 0; seen.size < n && tries < n * 6; tries++) {
      const part = await pg.getAttribute('#qr', 'data-part');
      if (!seen.has(part)) {
        await pg.locator('#qr').screenshot({ path: png });
        // The code may have advanced while the screenshot was taken: only count stable captures.
        if (await pg.getAttribute('#qr', 'data-part') !== part) continue;
        seen.add(part);
        for (let f = 0; f < 6; f++) {
          last = await decodeFile(png, args, `${label}-${part}`);
          if (args.length) { stats.frames++; if (!last.startsWith('DECODE_FAIL')) stats.ok++; }
          if (process.env.E2E_DEBUG) console.log('   ', label, part, last);
          if (!last.startsWith('DECODE_FAIL')) break;
        }
        if (last.startsWith('DECODE_FAIL') || last.startsWith('REPLY')) return last;
      }
      await pg.waitForTimeout(250);
    }
    return last;
  };
  const parts = Number(await page.getAttribute('#qr', 'data-parts'));
  const modules = await page.getAttribute('#qr', 'data-modules');
  console.log(`  phone shows ${parts} codes of ${modules}x${modules} modules`);
  check(parts > 1 && Number(modules) <= 29, 'reply split into small codes (<= 29x29 modules)');
  let r = await scanAll(page, [], 'full');
  check(r.startsWith('REPLY OK') && r.includes(`cid=${clientId}`) && r.includes(`codelen=${fakeCode.length}`),
        'parts decode with quirc, join, and pass the 3DS checks');
  r = await scanAll(page, CAM, 'cam');
  check(r.startsWith('REPLY OK'), 'still decodes at simulated 3DS camera quality');
  console.log(`  camera-quality frames decoded: ${stats.ok}/${stats.frames}`);
  // A busy background (text, e.g. a desk or a book behind the phone). With quirc's default
  // region limit (254) this used up every region label before the QR code was reached.
  const busy = path.join(tmp, 'busy.png');
  const lines = [];
  for (let i = 0; i < 60; i++) lines.push(crypto.randomBytes(100).toString('base64'));
  execFileSync('convert', ['-size', '640x480', 'xc:#9a9a9a', '-fill', '#202020', '-pointsize', '9',
                           '-annotate', '+0+10', lines.join('\n'), busy]);
  const BUSY = ['-resize', '220x220', '-blur', '0x1.0', busy, '+swap', '-gravity', 'center', '-composite'];
  stats.frames = stats.ok = 0;
  r = await scanAll(page, BUSY, 'busy');
  check(r.startsWith('REPLY OK'), 'decodes in front of a busy (text) background');

  // For comparison: the old single dense code under the same camera simulation.
  const single = await page.evaluate(() => {
    const s = JSON.parse(sessionStorage.getItem('s3ds-signin'));
    const qr = qrcodegen.QrCode.encodeText(s.reply, qrcodegen.QrCode.Ecc.LOW);
    const b = 4, px = Math.floor(440 * 3 / (qr.size + 2 * b)), c = document.createElement('canvas');
    c.width = c.height = px * (qr.size + 2 * b);
    const x = c.getContext('2d'); x.fillStyle = '#fff'; x.fillRect(0, 0, c.width, c.height); x.fillStyle = '#000';
    for (let i = 0; i < qr.size; i++) for (let j = 0; j < qr.size; j++) if (qr.getModule(j, i)) x.fillRect((j + b) * px, (i + b) * px, px, px);
    return { size: qr.size, data: c.toDataURL('image/png').split(',')[1] };
  });
  const singlePng = path.join(tmp, 'single.png');
  fs.writeFileSync(singlePng, Buffer.from(single.data, 'base64'));
  r = await decodeFile(singlePng, CAM, 'single-cam');
  console.log(`  old single code (${single.size}x${single.size}) at camera quality: ${r.split(' ')[0]}`);

  // Spotify returns to a different browser (e.g. via the Spotify app): no sessionStorage.
  const other = await browser.newContext(devices['iPhone 13']);
  const page3 = await other.newPage();
  await page3.goto(`${PAGE}?code=${fakeCode}&state=${state}.${clientId}`);
  check(await page3.isVisible('#view-code'), 'sign-in completes when the login returns to another browser');
  r = await scanAll(page3, [], 'other');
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
