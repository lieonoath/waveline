// Waveline phone sign-in page.
//
// Flow (OAuth 2.0 Authorization Code + PKCE, RFC 7636):
//   1. The 3DS shows its address on the home network. Opening it on the phone
//      redirects here with <this page>#v=1&c=<S256 challenge>&s=<state>[&id=<client id>]&h=<3DS address>.
//      The PKCE verifier stays on the 3DS; this page never sees it.
//   2. This page sends the user to Spotify's login with that challenge and state.
//   3. Spotify redirects back here with ?code=...&state=...
//   4. "Send to my 3DS" opens the 3DS's address with the code; the 3DS redeems it
//      together with its verifier.
// This page makes no network requests of its own and sends nothing anywhere else.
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
    ['view-landing', 'view-start', 'view-send', 'view-ready', 'view-error'].forEach(function (v) {
      var el = $(v);
      if (el) el.hidden = v !== id;
    });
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
    var port = parseInt(h.substr(8, 4), 16);
    return 'http://' + ip + (port === 80 ? '' : ':' + port);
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

  // ---- step 1: opened from the 3DS address -----------------------------------------------
  function startFromFragment(params) {
    var c = params.get('c'), s = params.get('s'), id = params.get('id') || '', h = params.get('h') || '';
    if (params.get('v') !== '1' || !isB64url(c, 43, 43) || !isB64url(s, 16, 64) || (id && !isClientId(id)) ||
        (h && !isHost(h))) {
      fail('This link is incomplete', 'On your 3DS choose Sign in with phone, then type the address it shows into this browser.');
      return;
    }
    if (!h) {
      fail('Update Waveline', 'This link came from an older version of Waveline on your 3DS. Install the latest version, then start again.');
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
      fail('This sign-in expired', 'Start again from your 3DS: press New code (Y), then type the address it shows into this browser.');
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
    if (!host) {   // the start link didn't include the 3DS's address (old Waveline version)
      clearSession();
      fail('Update Waveline', 'This sign-in started from an older version of Waveline on your 3DS. Install the latest version, then start again.');
      return;
    }
    renderReady(session);
  }

  // ---- step 3: hand the code to the 3DS ------------------------------------------------------
  // Open the 3DS's own address (it listens on the home network while the sign-in screen
  // is open). A top-level navigation, not a fetch, so it works from this HTTPS page. The code
  // is single-use and useless without the PKCE verifier that never leaves the 3DS.
  // Started by a tap (not automatically): browsers treat an automatic navigation right after
  // load as a redirect and drop this page from history, so Back couldn't return here.
  function sendToConsole(session) {
    session.sent = true;
    saveSession(session);
    show('view-send');
    $('send-cancel').onclick = function () { window.stop(); renderReady(session); };
    // If the 3DS can't be reached the browser may wait a long time: stop and explain.
    // (When the 3DS answers, this page is gone before the timer fires.)
    if (sendTimer) clearTimeout(sendTimer);
    sendTimer = setTimeout(function () {
      if (!$('view-send').hidden) { window.stop(); renderReady(session); }
    }, 8000);
    var q = new URLSearchParams({ s: session.s, id: session.cid, code: session.reply.split(';')[3] });
    location.assign(hostUrl(session.h) + '/c?' + q.toString());
  }
  var sendTimer = null;

  // Back from Spotify: one tap sends the login to the 3DS.
  function renderReady(session) {
    show('view-ready');
    $('guide').hidden = true;
    $('send-wifi').textContent = session.sent ? 'Try again' : 'Send to my 3DS';
    $('send-wifi').onclick = function () { sendToConsole(session); };
    $('ready-intro').textContent = session.sent
      ? 'Your phone couldn\u2019t reach the 3DS. Check that the phone is on the same Wi-Fi as the 3DS (not mobile data or a guest network) and that the 3DS still shows the sign-in screen, then try again.'
      : 'You\u2019re logged in to Spotify. Tap the button to finish signing in on your 3DS.';
    $('done').onclick = function () {
      clearSession();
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
      if (existing && existing.reply && existing.h) renderReady(existing);
      else if (existing) renderStart(existing);
      else show('view-landing');
    }
  }
  // Never fail silently: show unexpected script errors on the page.
  window.addEventListener('error', function (e) {
    try { fail('Something went wrong on this page', String(e.message || e) + '. Reload the page and try again.'); } catch (x) { /* ignore */ }
  });
  // Opening a new 3DS address while this tab is open only changes the #fragment.
  window.addEventListener('hashchange', route);
  // Back from the 3DS's page may restore this page from the back/forward cache.
  window.addEventListener('pageshow', function (e) { if (e.persisted) route(); });
  route();
})();
