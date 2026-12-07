// Waveline phone sign-in page.
//
// Flow (OAuth 2.0 Authorization Code + PKCE, RFC 7636):
//   1. The 3DS shows a QR code: <this page>#v=1&c=<S256 challenge>&s=<state>[&id=<client id>][&h=<3DS address>]
//      The PKCE verifier stays on the 3DS; this page never sees it.
//   2. This page sends the user to Spotify's login with that challenge and state.
//   3. Spotify redirects back here with ?code=...&state=...
//   4. The page opens the 3DS's own address on the home network (h= in the QR code)
//      with the code; the 3DS redeems it together with its verifier. If the phone
//      can't reach the 3DS, it shows "S3DSP1;<state>;<client id>;<code>" as a few
//      small cycling QR codes for the 3DS camera instead.
// No network requests are made from this page and nothing is sent anywhere.
'use strict';

(function () {
  var SCOPES = [
    'user-read-playback-state', 'user-modify-playback-state', 'user-read-currently-playing',
    'user-read-recently-played', 'user-library-read', 'user-library-modify',
    'playlist-read-private', 'playlist-read-collaborative', 'user-follow-read'
  ].join(' ');
  var SESSION_KEY = 's3ds-signin';
  var CLIENT_KEY = 's3ds-client-id';
  var MAX_AGE_MS = 20 * 60 * 1000;

  var redirectUri = location.origin + location.pathname;
  var $ = function (id) { return document.getElementById(id); };

  function show(id) {
    ['view-landing', 'view-start', 'view-send', 'view-code', 'view-error'].forEach(function (v) { $(v).hidden = v !== id; });
    if (id !== 'view-code' && cycleTimer) { clearInterval(cycleTimer); cycleTimer = null; }
  }

  function fail(title, text) {
    $('error-title').textContent = title;
    $('error-text').textContent = text;
    show('view-error');
  }

  function isClientId(s) { return /^[0-9a-fA-F]{32}$/.test(s); }
  // The 3DS's address on the home network: 8 hex digits of IPv4 + 4 of port.
  function isHost(h) { return /^[0-9a-f]{12}$/.test(h); }
  function hostUrl(h) {
    var ip = [0, 2, 4, 6].map(function (i) { return parseInt(h.substr(i, 2), 16); }).join('.');
    return 'http://' + ip + ':' + parseInt(h.substr(8, 4), 16);
  }
  function isB64url(s, min, max) { return typeof s === 'string' && s.length >= min && s.length <= max && /^[A-Za-z0-9_-]+$/.test(s); }

  function loadSession() {
    try {
      var s = JSON.parse(sessionStorage.getItem(SESSION_KEY) || 'null');
      if (s && Date.now() - s.t < MAX_AGE_MS) return s;
    } catch (e) { /* ignore */ }
    return null;
  }
  function saveSession(s) { sessionStorage.setItem(SESSION_KEY, JSON.stringify(s)); }
  function clearSession() { sessionStorage.removeItem(SESSION_KEY); }

  function storedClientId() {
    try { return localStorage.getItem(CLIENT_KEY) || ''; } catch (e) { return ''; }
  }
  function rememberClientId(id) {
    try { localStorage.setItem(CLIENT_KEY, id); } catch (e) { /* private mode */ }
  }

  // ---- guide ---------------------------------------------------------------------
  $('redirect-uri').textContent = redirectUri;
  $('copy').addEventListener('click', function () {
    var done = function () { $('copy').textContent = 'Copied'; setTimeout(function () { $('copy').textContent = 'Copy'; }, 1500); };
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(redirectUri).then(done, function () { selectText($('redirect-uri')); });
    } else {
      selectText($('redirect-uri'));
    }
  });
  function selectText(el) {
    var r = document.createRange();
    r.selectNodeContents(el);
    var sel = window.getSelection();
    sel.removeAllRanges();
    sel.addRange(r);
  }

  // ---- step 1: opened from the 3DS QR code -----------------------------------------------
  function startFromFragment(params) {
    var c = params.get('c'), s = params.get('s'), id = params.get('id') || '', h = params.get('h') || '';
    if (params.get('v') !== '1' || !isB64url(c, 43, 43) || !isB64url(s, 16, 64) || (id && !isClientId(id)) ||
        (h && !isHost(h))) {
      fail('This link is incomplete', 'Scan the QR code on your 3DS again with your camera app.');
      return;
    }
    var session = { c: c, s: s, id: id, h: h, t: Date.now() };
    saveSession(session);
    // Keep the challenge out of the address bar and browser history.
    history.replaceState(null, '', redirectUri);
    renderStart(session);
  }

  function renderStart(session) {
    show('view-start');
    var input = $('client-id');
    if (session.id) {
      $('known-id').hidden = false;
      $('ask-id').hidden = true;
      $('guide').hidden = true;
    } else {
      $('known-id').hidden = true;
      $('ask-id').hidden = false;
      input.value = storedClientId();
      if (!input.value) $('guide').open = true;
    }
    $('continue').onclick = function () {
      var id = session.id || input.value.trim();
      if (!isClientId(id)) {
        $('id-hint').textContent = 'That doesn’t look like a Client ID. It is 32 letters and numbers, from your app’s Settings.';
        $('id-hint').className = 'hint bad';
        input.focus();
        return;
      }
      if (!session.id) rememberClientId(id);
      session.cid = id;
      session.t = Date.now();
      saveSession(session);
      var q = new URLSearchParams({
        client_id: id,
        response_type: 'code',
        redirect_uri: redirectUri,
        // The Client ID (and the 3DS's address) ride along in `state` so the page can finish
        // even if Spotify's login returns to a different tab or browser (e.g. the Spotify app).
        state: session.s + '.' + id + (session.h ? '.' + session.h : ''),
        code_challenge: session.c,
        code_challenge_method: 'S256',
        scope: SCOPES
      });
      location.assign('https://accounts.spotify.com/authorize?' + q.toString());
    };
  }

  // ---- step 2: back from Spotify --------------------------------------------------------
  function handleCallback(query) {
    var session = loadSession();
    history.replaceState(null, '', redirectUri);   // remove ?code= from the address bar / history
    var err = query.get('error');
    if (err) {
      if (err === 'access_denied') fail('Sign-in cancelled', 'You chose not to connect Waveline. Nothing was changed.');
      else fail('Spotify reported a problem', 'Error: ' + err + '. Check that the Redirect URI in your Spotify app is exactly ' + redirectUri);
      clearSession();
      return;
    }
    var code = query.get('code'), state = query.get('state') || '';
    var sp = state.split('.');
    var s3ds = sp[0];
    var cid = sp.length > 1 ? sp[1] : (session && session.cid);
    var host = sp.length > 2 ? sp[2] : (session && session.h) || '';
    if (!isB64url(s3ds, 16, 64) || !isClientId(cid || '') || (host && !isHost(host)) || sp.length > 3) {
      clearSession();
      fail('This sign-in expired', 'Start again from your 3DS: choose New QR code and scan it with this phone.');
      return;
    }
    // When this tab started the sign-in, it must be the same one. (A different tab or
    // browser has no record of it; the 3DS still checks the state before accepting.)
    if (session && session.s && session.s !== s3ds) {
      clearSession();
      fail('Security check failed', 'This sign-in didn\u2019t match the one started on your 3DS, so it was stopped.');
      return;
    }
    if (!/^[A-Za-z0-9._~-]{16,1024}$/.test(code || '')) {
      clearSession();
      fail('Unexpected reply from Spotify', 'Please try again.');
      return;
    }
    session = session || {};
    session.s = s3ds;
    session.cid = cid;
    session.h = host;
    session.t = Date.now();
    session.reply = 'S3DSP1;' + session.s + ';' + session.cid + ';' + code;
    saveSession(session);
    renderCode(session.reply, session);
  }

  // ---- step 3: hand the code to the 3DS ------------------------------------------------------
  // Preferred: open the 3DS's own address (it listens on the home network while it shows its
  // QR code). A top-level navigation, not a fetch, so it works from this HTTPS page. The code
  // is single-use and useless without the PKCE verifier that never leaves the 3DS.
  // Started by a tap (not automatically): browsers treat an automatic navigation right after
  // load as a redirect and drop this page from history, so Back couldn't return to the QR codes.
  function sendToConsole(session) {
    session.sent = true;
    saveSession(session);
    show('view-send');
    $('send-qr').onclick = function () { window.stop(); renderCode(session.reply, session); };
    // If the 3DS can't be reached the browser may wait a long time: stop and fall back.
    // (When the 3DS answers, this page is gone before the timer fires.)
    if (sendTimer) clearTimeout(sendTimer);
    sendTimer = setTimeout(function () {
      if (!$('view-send').hidden) { window.stop(); renderCode(session.reply, session); }
    }, 6000);
    var q = new URLSearchParams({ s: session.s, id: session.cid, code: session.reply.split(';')[3] });
    location.assign(hostUrl(session.h) + '/c?' + q.toString());
  }
  var sendTimer = null;

  // Spotify's codes are a few hundred characters: as one QR code (about 69x69) that is
  // too dense for the 3DS camera (0.3 MP, fixed focus). Split the reply into small
  // 29x29 codes (QR version 3: 53 bytes) "S3D2<i><n><tag><chunk>" and cycle through
  // them; the 3DS keeps the parts it has and joins them in any order.
  //   i, n: one base-36 digit each (1-based), tag: first 4 characters of the state.
  var PART_BYTES = 53;
  var PART_MS = 800;
  var cycleTimer = null;

  function splitReply(text) {
    var tag = text.split(';')[1].slice(0, 4);
    var room = PART_BYTES - 10;
    var n = Math.max(1, Math.ceil(text.length / room));
    var per = Math.ceil(text.length / n);
    var parts = [];
    for (var i = 0; i < n; i++)
      parts.push('S3D2' + (i + 1).toString(36) + n.toString(36) + tag + text.slice(i * per, (i + 1) * per));
    return parts;
  }

  function drawQr(canvas, text) {
    var qr = qrcodegen.QrCode.encodeText(text, qrcodegen.QrCode.Ecc.LOW);
    var border = 4;
    var box = canvas.parentElement, cs = getComputedStyle(box);
    var inner = box.clientWidth - parseFloat(cs.paddingLeft) - parseFloat(cs.paddingRight);
    var cssSize = Math.min(inner > 0 ? inner : window.innerWidth - 64, 440);
    var dpr = window.devicePixelRatio || 1;
    var px = Math.max(1, Math.floor(cssSize * dpr / (qr.size + border * 2)));
    var full = px * (qr.size + border * 2);
    canvas.width = full;
    canvas.height = full;
    canvas.style.width = (full / dpr) + 'px';
    canvas.style.height = (full / dpr) + 'px';
    var ctx = canvas.getContext('2d');
    ctx.fillStyle = '#ffffff';
    ctx.fillRect(0, 0, full, full);
    ctx.fillStyle = '#000000';
    for (var y = 0; y < qr.size; y++)
      for (var x = 0; x < qr.size; x++)
        if (qr.getModule(x, y)) ctx.fillRect((x + border) * px, (y + border) * px, px, px);
    canvas.dataset.modules = String(qr.size);
    canvas.dataset.text = text;
  }

  function renderCode(text, session) {
    show('view-code');
    // With the 3DS's address: one tap sends the login over Wi-Fi; the QR codes are the fallback.
    var wifi = !!(session && session.h);
    var send = $('send-wifi');
    send.hidden = !wifi;
    send.textContent = session && session.sent ? 'Try sending to my 3DS again' : 'Send to my 3DS';
    send.onclick = function () { sendToConsole(session); };
    $('code-intro').textContent = !wifi
      ? 'On your 3DS press A (Scan phone\u2019s code) and point the camera at this code.'
      : session.sent
        ? 'Your phone couldn\u2019t reach the 3DS (is it on the same Wi-Fi?). Try again, or on your 3DS press A and scan the code below.'
        : 'Tap the button to finish. (Phone on another network? On your 3DS press A and scan the code below.)';
    $('guide').hidden = true;
    var canvas = $('qr');
    var parts = splitReply(text);
    var dots = $('qr-dots');
    dots.textContent = '';
    parts.forEach(function () { dots.appendChild(document.createElement('span')); });
    var i = 0;
    function step() {
      drawQr(canvas, parts[i]);
      canvas.dataset.part = String(i + 1);
      canvas.dataset.parts = String(parts.length);
      Array.prototype.forEach.call(dots.children, function (d, k) { d.className = k === i ? 'on' : ''; });
      i = (i + 1) % parts.length;
    }
    if (cycleTimer) clearInterval(cycleTimer);
    step();
    if (parts.length > 1) cycleTimer = setInterval(step, PART_MS);
    $('done').onclick = function () {
      clearSession();
      if (cycleTimer) clearInterval(cycleTimer);
      cycleTimer = null;
      var ctx = canvas.getContext('2d');
      ctx.fillStyle = '#ffffff';
      ctx.fillRect(0, 0, canvas.width, canvas.height);
      fail('All done', 'You can close this page. Enjoy Waveline!');
      $('view-error').className = 'card';
    };
  }

  // ---- routing ------------------------------------------------------------------------------
  function route() {
    var query = new URLSearchParams(location.search);
    var frag = new URLSearchParams(location.hash.replace(/^#/, ''));
    if (query.has('code') || query.has('error')) {
      handleCallback(query);
    } else if (frag.has('c')) {
      $('guide').hidden = false;
      startFromFragment(frag);
    } else {
      var existing = loadSession();
      if (existing && existing.reply) renderCode(existing.reply, existing);
      else if (existing) renderStart(existing);
      else show('view-landing');
    }
  }
  // Scanning a new 3DS code while this tab is open only changes the #fragment.
  window.addEventListener('hashchange', route);
  // Back from the 3DS's page may restore this page from the back/forward cache.
  window.addEventListener('pageshow', function (e) { if (e.persisted) route(); });
  route();
})();
