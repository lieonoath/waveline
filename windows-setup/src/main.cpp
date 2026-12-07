// Waveline Setup - Windows companion utility
//
// Links a Spotify account to Waveline without typing a password on the 3DS:
//   1. Paste your Spotify app's Client ID.
//   2. CONNECT SPOTIFY -> approve in your browser (OAuth Authorization Code + PKCE,
//      no client secret anywhere).
//   3. Scan the QR code with Waveline (encrypted, one-time LAN handoff), or
//      save config.json to the SD card.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include "core.h"
#include "setupconfig.h"   // generated: S3DS_DEFAULT_CLIENT_ID
#include "qrcodegen.hpp"

#include <atomic>
#include <cstdio>
#include <ctime>
#include <memory>
#include <thread>

using namespace setup;

namespace {

// ---- palette (matches the 3DS app) -------------------------------------------------
const COLORREF C_BG = RGB(11, 11, 17);
const COLORREF C_CARD = RGB(24, 24, 36);
const COLORREF C_CARD2 = RGB(36, 36, 52);
const COLORREF C_TEXT = RGB(244, 244, 250);
const COLORREF C_DIM = RGB(170, 170, 190);
const COLORREF C_FAINT = RGB(110, 110, 132);
const COLORREF C_CORAL = RGB(255, 92, 122);
const COLORREF C_VIOLET = RGB(124, 92, 255);
const COLORREF C_GOOD = RGB(70, 220, 140);
const COLORREF C_BAD = RGB(255, 96, 96);

enum {
    ID_CLIENT = 100, ID_REDIRECT, ID_DASH, ID_COPY, ID_CONNECT, ID_SD, ID_SAVE, ID_NEWQR, ID_NET, ID_REVOKE, ID_HELP,
    WM_APP_STATUS = WM_APP + 1, WM_APP_DONE, TIMER_TICK = 1,
};

struct AppState {
    HWND wnd = nullptr;
    HWND client = nullptr, redirect = nullptr;
    HWND btn[16] = {};
    HFONT fTitle = nullptr, fH = nullptr, fBody = nullptr, fSmall = nullptr, fMono = nullptr, fBtn = nullptr;
    HBRUSH brBg = nullptr, brCard = nullptr, brEdit = nullptr;
    float dpi = 1.0f;
    enum Stage { Start, Connecting, Connected } stage = Start;
    std::wstring status = L"";
    bool statusError = false;
    Account account;
    HandoffServer server;
    HandoffInfo handoff;
    std::vector<std::string> ips;
    size_t ipIndex = 0;
    std::vector<std::vector<bool>> qr;
    std::atomic<bool> cancel{false};
    std::thread worker;
    bool delivered = false;
} g;

int S(float v) { return (int)(v * g.dpi + 0.5f); }

HFONT makeFont(int px, int weight, const wchar_t* face = L"Segoe UI")
{
    return CreateFontW(-S((float)px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

void setStatus(const std::wstring& s, bool error = false)
{
    g.status = s;
    g.statusError = error;
    InvalidateRect(g.wnd, nullptr, FALSE);
}

void buildQr(const std::string& text)
{
    using qrcodegen::QrCode;
    QrCode q = QrCode::encodeText(text.c_str(), QrCode::Ecc::MEDIUM);
    g.qr.assign(q.getSize(), std::vector<bool>(q.getSize()));
    for (int y = 0; y < q.getSize(); y++)
        for (int x = 0; x < q.getSize(); x++) g.qr[y][x] = q.getModule(x, y);
}

void startHandoff()
{
    if (g.ips.empty()) g.ips = lanAddresses();
    if (g.ips.empty()) {
        g.qr.clear();
        setStatus(L"No network connection found on this PC. Use \"Save to SD card\" instead.", true);
        return;
    }
    if (g.ipIndex >= g.ips.size()) g.ipIndex = 0;
    std::wstring err;
    if (!g.server.start(g.account, g.ips[g.ipIndex], g.handoff, err)) {
        g.qr.clear();
        setStatus(err + L" Use \"Save to SD card\" instead.", true);
        return;
    }
    g.delivered = false;
    buildQr(g.handoff.qrText);
    setStatus(L"Waiting for your 3DS to scan the code\u2026");
}

void layout()
{
    RECT rc;
    GetClientRect(g.wnd, &rc);
    int W = rc.right;
    int x = S(28), w = W - S(56);
    // Step 1 card: dashboard + redirect
    MoveWindow(g.btn[ID_DASH - 100], x + S(18), S(160), S(220), S(34), TRUE);
    MoveWindow(g.redirect, x + S(18), S(222), w - S(130), S(26), TRUE);
    MoveWindow(g.btn[ID_COPY - 100], x + w - S(104), S(220), S(86), S(30), TRUE);
    // Step 2: client id + connect
    MoveWindow(g.client, x + S(18), S(314), w - S(36), S(28), TRUE);
    MoveWindow(g.btn[ID_CONNECT - 100], x + S(18), S(356), w - S(36), S(44), TRUE);
    // Step 3 buttons
    int by = S(612);
    int bw = (w - S(36) - S(16)) / 3;
    MoveWindow(g.btn[ID_SD - 100], x + S(18), by, bw, S(34), TRUE);
    MoveWindow(g.btn[ID_SAVE - 100], x + S(18) + bw + S(8), by, bw, S(34), TRUE);
    MoveWindow(g.btn[ID_NEWQR - 100], x + S(18) + (bw + S(8)) * 2, by, bw, S(34), TRUE);
    MoveWindow(g.btn[ID_NET - 100], x + w - S(190), S(452), S(172), S(26), TRUE);
    // footer
    MoveWindow(g.btn[ID_REVOKE - 100], x, S(676), S(200), S(26), TRUE);
    MoveWindow(g.btn[ID_HELP - 100], x + w - S(120), S(676), S(120), S(26), TRUE);
    bool connected = g.stage == AppState::Connected;
    for (int id : {ID_SD, ID_SAVE, ID_NEWQR, ID_NET}) ShowWindow(g.btn[id - 100], connected ? SW_SHOW : SW_HIDE);
    EnableWindow(g.btn[ID_CONNECT - 100], g.stage != AppState::Connecting);
}

// ---- painting -------------------------------------------------------------------------------
void fillRound(HDC dc, RECT r, int radius, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    HPEN p = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

void gradient(HDC dc, RECT r, COLORREF a, COLORREF b, bool horizontal)
{
    TRIVERTEX v[2] = {{r.left, r.top, (COLOR16)(GetRValue(a) << 8), (COLOR16)(GetGValue(a) << 8), (COLOR16)(GetBValue(a) << 8), 0},
                      {r.right, r.bottom, (COLOR16)(GetRValue(b) << 8), (COLOR16)(GetGValue(b) << 8), (COLOR16)(GetBValue(b) << 8), 0}};
    GRADIENT_RECT gr = {0, 1};
    GradientFill(dc, v, 2, &gr, 1, horizontal ? GRADIENT_FILL_RECT_H : GRADIENT_FILL_RECT_V);
}

void textAt(HDC dc, const std::wstring& s, RECT r, HFONT f, COLORREF c, UINT flags = DT_LEFT | DT_TOP | DT_WORDBREAK)
{
    SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, s.c_str(), -1, &r, flags | DT_NOPREFIX);
}

void stepBadge(HDC dc, int x, int y, int n, bool done, bool active)
{
    RECT r = {x, y, x + S(26), y + S(26)};
    if (done || active) {
        HRGN rg = CreateEllipticRgn(r.left, r.top, r.right + 1, r.bottom + 1);
        SelectClipRgn(dc, rg);
        gradient(dc, r, C_CORAL, C_VIOLET, true);
        SelectClipRgn(dc, nullptr);
        DeleteObject(rg);
    } else {
        HBRUSH b = CreateSolidBrush(C_CARD2);
        HGDIOBJ ob = SelectObject(dc, b);
        HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
        Ellipse(dc, r.left, r.top, r.right + 1, r.bottom + 1);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
    }
    textAt(dc, done ? L"\u2713" : std::to_wstring(n), r, g.fH, C_TEXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void paint(HDC dc, RECT rc)
{
    int W = rc.right, x = S(28), w = W - S(56);
    HBRUSH bg = CreateSolidBrush(C_BG);
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    RECT glow = {0, 0, W, S(120)};
    gradient(dc, glow, RGB(34, 22, 52), C_BG, false);

    // Header with emblem
    HICON ic = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, S(56), S(56), 0);
    if (ic) { DrawIconEx(dc, x, S(26), ic, S(56), S(56), 0, nullptr, DI_NORMAL); DestroyIcon(ic); }
    textAt(dc, L"Waveline Setup", {x + S(72), S(26), W, S(64)}, g.fTitle, C_TEXT, DT_LEFT | DT_SINGLELINE);
    textAt(dc, L"Connect your Spotify account to your Nintendo 3DS in three steps.", {x + S(72), S(62), W - S(20), S(90)},
           g.fBody, C_DIM, DT_LEFT | DT_SINGLELINE);

    bool connected = g.stage == AppState::Connected;
    // Step 1
    RECT c1 = {x, S(102), x + w, S(264)};
    fillRound(dc, c1, S(18), C_CARD);
    stepBadge(dc, x + S(18), S(116), 1, connected || GetWindowTextLengthW(g.client) > 0, !connected);
    textAt(dc, L"Create a free Spotify app (one time only)", {x + S(54), S(118), x + w, S(142)}, g.fH, C_TEXT,
           DT_LEFT | DT_SINGLELINE);
    textAt(dc, L"Create an app, tick \"Web API\", and add this Redirect URI:", {x + S(18), S(198), x + w - S(18), S(220)},
           g.fSmall, C_DIM, DT_LEFT | DT_SINGLELINE);
    textAt(dc, L"Opens developer.spotify.com", {x + S(250), S(168), x + w, S(190)}, g.fSmall, C_FAINT, DT_LEFT | DT_SINGLELINE);

    // Step 2
    RECT c2 = {x, S(276), x + w, S(414)};
    fillRound(dc, c2, S(18), C_CARD);
    stepBadge(dc, x + S(18), S(286), 2, connected, g.stage != AppState::Connected);
    textAt(dc, L"Paste your Client ID and connect", {x + S(54), S(288), x + w, S(312)}, g.fH, C_TEXT, DT_LEFT | DT_SINGLELINE);

    // Step 3
    RECT c3 = {x, S(426), x + w, S(658)};
    fillRound(dc, c3, S(18), C_CARD);
    stepBadge(dc, x + S(18), S(438), 3, g.delivered, connected);
    textAt(dc, L"Send the login to your 3DS", {x + S(54), S(440), x + w, S(464)}, g.fH, connected ? C_TEXT : C_FAINT,
           DT_LEFT | DT_SINGLELINE);
    if (!connected) {
        textAt(dc, L"After connecting, a QR code appears here. On the 3DS open Waveline \u2192 Sign in \u2192 Scan QR code. "
                   L"You can also save the login to the SD card instead.",
               {x + S(18), S(480), x + w - S(18), S(600)}, g.fBody, C_FAINT);
    } else {
        // QR code
        int qx = x + S(18), qy = S(486), qs = S(118);
        RECT qr = {qx, qy, qx + qs, qy + qs};
        HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
        FillRect(dc, &qr, white);
        DeleteObject(white);
        if (!g.qr.empty() && !g.delivered && g.server.running()) {
            int n = (int)g.qr.size();
            int border = S(6);
            float cell = (qs - border * 2) / (float)n;
            HBRUSH black = CreateSolidBrush(RGB(10, 10, 16));
            for (int yy = 0; yy < n; yy++)
                for (int xx = 0; xx < n; xx++)
                    if (g.qr[yy][xx]) {
                        RECT m = {qx + border + (int)(xx * cell), qy + border + (int)(yy * cell),
                                  qx + border + (int)((xx + 1) * cell + 0.5f), qy + border + (int)((yy + 1) * cell + 0.5f)};
                        FillRect(dc, &m, black);
                    }
            DeleteObject(black);
        } else {
            textAt(dc, g.delivered ? L"\u2713" : L"Expired", qr, g.delivered ? g.fTitle : g.fBody,
                   g.delivered ? C_GOOD : C_FAINT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        int tx = qx + qs + S(18);
        std::wstring who = L"Connected as " + widen(g.account.displayName);
        textAt(dc, who, {tx, S(484), x + w - S(18), S(506)}, g.fH, C_GOOD, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        std::wstring info;
        if (g.delivered) {
            info = L"Delivered to your 3DS! Waveline is now signed in. You can close this window.";
        } else if (g.server.running()) {
            long left = (long)(g.handoff.expiresAt - (int64_t)time(nullptr));
            if (left < 0) left = 0;
            wchar_t buf[256];
            swprintf(buf, 256, L"On your 3DS: Waveline \u2192 Scan QR code. Keep both on the same Wi-Fi.\n"
                               L"Code works once and expires in %ld:%02ld.\nPC address: %hs:%d",
                     left / 60, left % 60, g.handoff.ip.c_str(), g.handoff.port);
            info = buf;
        } else {
            info = L"This code expired. Click \"New QR code\" or save to the SD card.";
        }
        textAt(dc, info, {tx, S(510), x + w - S(18), S(604)}, g.fSmall, C_DIM);
    }

    // status line (under the Connect button)
    if (!g.status.empty()) {
        RECT r = {x + S(20), S(404), x + w - S(10), S(424)};
        textAt(dc, g.status, r, g.fSmall, g.statusError ? C_BAD : C_DIM, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

void drawButton(const DRAWITEMSTRUCT* d)
{
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    int id = (int)d->CtlID;
    bool pressed = d->itemState & ODS_SELECTED;
    bool disabled = d->itemState & ODS_DISABLED;
    HBRUSH bg = CreateSolidBrush(id == ID_REVOKE || id == ID_HELP ? C_BG : C_CARD);
    FillRect(dc, &r, bg);
    DeleteObject(bg);
    wchar_t label[128];
    GetWindowTextW(d->hwndItem, label, 128);
    if (id == ID_REVOKE || id == ID_HELP) {
        textAt(dc, label, r, g.fSmall, pressed ? C_TEXT : C_CORAL, (id == ID_HELP ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    bool primary = id == ID_CONNECT || id == ID_DASH;
    int rad = r.bottom - r.top;
    HRGN rg = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, rad, rad);
    SelectClipRgn(dc, rg);
    if (primary && !disabled) {
        gradient(dc, r, pressed ? RGB(220, 70, 100) : C_CORAL, pressed ? RGB(100, 70, 220) : C_VIOLET, true);
    } else {
        HBRUSH b = CreateSolidBrush(disabled ? C_CARD : pressed ? RGB(60, 60, 84) : C_CARD2);
        FillRect(dc, &r, b);
        DeleteObject(b);
    }
    SelectClipRgn(dc, nullptr);
    DeleteObject(rg);
    textAt(dc, label, r, primary ? g.fBtn : g.fSmall, disabled ? C_FAINT : C_TEXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// ---- actions -----------------------------------------------------------------------------------------
void onConnect()
{
    if (g.stage == AppState::Connecting) return;
    wchar_t buf[128];
    GetWindowTextW(g.client, buf, 128);
    std::string clientId = narrow(buf);
    g.server.stop();
    g.stage = AppState::Connecting;
    g.cancel = false;
    SetWindowTextW(g.btn[ID_CONNECT - 100], L"CONNECTING\u2026");
    layout();
    if (g.worker.joinable()) g.worker.join();
    HWND wnd = g.wnd;
    g.worker = std::thread([clientId, wnd] {
        auto* acc = new Account();
        std::wstring err;
        bool ok = authorize(clientId, [wnd](const std::wstring& s) { PostMessageW(wnd, WM_APP_STATUS, 0, (LPARAM)new std::wstring(s)); },
                            g.cancel, *acc, err);
        if (!ok) { delete acc; acc = nullptr; }
        PostMessageW(wnd, WM_APP_DONE, (WPARAM)acc, (LPARAM)new std::wstring(err));
    });
}

void onSaveToSd()
{
    std::string json = configJson(g.account);
    auto drives = removableDrives();
    std::wstring target;
    if (!drives.empty()) {
        std::wstring q = L"Save the login to the SD card in drive " + drives[0] + L" ?\n\nIt will be written to " + drives[0] +
                         L"3ds\\Waveline\\config.json\n\nChoose No to pick a different folder.";
        int r = MessageBoxW(g.wnd, q.c_str(), L"Save to SD card", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (r == IDCANCEL) return;
        if (r == IDYES) target = drives[0];
    }
    if (target.empty()) {
        BROWSEINFOW bi{};
        bi.hwndOwner = g.wnd;
        bi.lpszTitle = L"Select the root of your 3DS SD card";
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
        if (!pidl) return;
        wchar_t path[MAX_PATH];
        if (SHGetPathFromIDListW(pidl, path)) target = path;
        CoTaskMemFree(pidl);
        if (target.empty()) return;
    }
    std::wstring written, err;
    if (writeConfigTo(target, json, written, err)) {
        setStatus(L"Saved to " + written);
        MessageBoxW(g.wnd,
                    (L"Saved!\n\n" + written +
                     L"\n\nPut the SD card back in your 3DS and open Waveline. It imports the login automatically "
                     L"(or choose \"Import from SD card\"), stores it encrypted for that console and deletes this file.")
                        .c_str(),
                    L"Waveline Setup", MB_OK | MB_ICONINFORMATION);
    } else {
        setStatus(err, true);
    }
    SecureZeroMemory(&json[0], json.size());
}

void onSaveFile()
{
    wchar_t path[MAX_PATH] = L"config.json";
    OPENFILENAMEW of{};
    of.lStructSize = sizeof of;
    of.hwndOwner = g.wnd;
    of.lpstrFilter = L"JSON files\0*.json\0All files\0*.*\0";
    of.lpstrFile = path;
    of.nMaxFile = MAX_PATH;
    of.lpstrTitle = L"Save Waveline config";
    of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    of.lpstrDefExt = L"json";
    if (!GetSaveFileNameW(&of)) return;
    std::string json = configJson(g.account);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD w = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, json.data(), (DWORD)json.size(), &w, nullptr);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    SecureZeroMemory(&json[0], json.size());
    setStatus(ok ? std::wstring(L"Saved. Copy it to SD:/3ds/Waveline/config.json") : std::wstring(L"Couldn't save the file."), !ok);
}

void showHelp()
{
    MessageBoxW(g.wnd,
                L"Getting a Client ID\n"
                L"1. Click \"Open Spotify Dashboard\" and log in.\n"
                L"2. Create app: any name/description. Redirect URI: http://127.0.0.1:8888/callback\n"
                L"3. Tick \"Web API\", accept the terms, Save.\n"
                L"4. Open the app's Settings and copy the Client ID.\n\n"
                L"Requirements\n"
                L"\u2022 Spotify Premium (Spotify only allows playback control for Premium).\n"
                L"\u2022 Apps in Development Mode: add your account email under User Management.\n\n"
                L"QR code doesn't work?\n"
                L"\u2022 PC and 3DS must be on the same Wi-Fi network.\n"
                L"\u2022 Allow \"Waveline Setup\" when Windows Firewall asks (Private networks).\n"
                L"\u2022 Use \"Change network\" if your PC has several adapters.\n"
                L"\u2022 Or use \"Save to SD card\".\n\n"
                L"Security\n"
                L"\u2022 No password or client secret is stored. The QR code contains only a one-time\n"
                L"  address and key; the login itself travels encrypted and the code expires in 10 minutes.\n"
                L"\u2022 Revoke at any time: spotify.com/account/apps",
                L"Waveline Setup \u2013 Help", MB_OK | MB_ICONINFORMATION);
}

LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        g.wnd = h;
        HDC dc = GetDC(h);
        g.dpi = GetDeviceCaps(dc, LOGPIXELSY) / 96.0f;
        ReleaseDC(h, dc);
        g.fTitle = makeFont(28, FW_BOLD, L"Segoe UI Semibold");
        g.fH = makeFont(16, FW_SEMIBOLD);
        g.fBody = makeFont(14, FW_NORMAL);
        g.fSmall = makeFont(13, FW_NORMAL);
        g.fMono = makeFont(14, FW_NORMAL, L"Consolas");
        g.fBtn = makeFont(15, FW_BOLD);
        g.brBg = CreateSolidBrush(C_BG);
        g.brCard = CreateSolidBrush(C_CARD);
        g.brEdit = CreateSolidBrush(C_CARD2);
        auto mk = [&](int id, const wchar_t* label) {
            g.btn[id - 100] = CreateWindowW(L"BUTTON", label, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 10, 10, h,
                                            (HMENU)(INT_PTR)id, nullptr, nullptr);
        };
        mk(ID_DASH, L"Open Spotify Dashboard");
        mk(ID_COPY, L"Copy");
        mk(ID_CONNECT, L"CONNECT SPOTIFY");
        mk(ID_SD, L"Save to SD card\u2026");
        mk(ID_SAVE, L"Save config file\u2026");
        mk(ID_NEWQR, L"New QR code");
        mk(ID_NET, L"Change network");
        mk(ID_REVOKE, L"How to revoke access \u2197");
        mk(ID_HELP, L"Help");
        g.client = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, h,
                                   (HMENU)ID_CLIENT, nullptr, nullptr);
        SendMessageW(g.client, EM_SETCUEBANNER, TRUE, (LPARAM)L"Client ID (32 characters)");
        SendMessageW(g.client, EM_SETLIMITTEXT, 64, 0);
        g.redirect = CreateWindowExW(0, L"EDIT", widen(kRedirectUri).c_str(), WS_CHILD | WS_VISIBLE | ES_READONLY | ES_AUTOHSCROLL,
                                     0, 0, 10, 10, h, (HMENU)ID_REDIRECT, nullptr, nullptr);
        SendMessageW(g.client, WM_SETFONT, (WPARAM)g.fMono, TRUE);
        SendMessageW(g.redirect, WM_SETFONT, (WPARAM)g.fMono, TRUE);
        // Remember the last Client ID (it's not a secret)
        wchar_t saved[128] = {0};
        DWORD sz = sizeof saved;
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Waveline Setup", L"ClientId", RRF_RT_REG_SZ, nullptr, saved, &sz) == ERROR_SUCCESS)
            SetWindowTextW(g.client, saved);
        else if (S3DS_DEFAULT_CLIENT_ID[0])   // built-in Client ID: nothing to type
            SetWindowTextW(g.client, widen(S3DS_DEFAULT_CLIENT_ID).c_str());
        SetTimer(h, TIMER_TICK, 500, nullptr);
        layout();
        return 0;
    }
    case WM_SIZE: layout(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ old = SelectObject(mem, bmp);
        paint(mem, rc);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, (HWND)lp == g.redirect ? C_CORAL : C_TEXT);
        SetBkColor(dc, C_CARD2);
        return (LRESULT)g.brEdit;
    }
    case WM_DRAWITEM: drawButton((const DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_TIMER:
        if (g.stage == AppState::Connected) {
            if (g.server.delivered() && !g.delivered) {
                g.delivered = true;
                g.server.stop();
                setStatus(L"\u2713 Your 3DS received the login. Enjoy!");
                FlashWindow(h, TRUE);
            }
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_DASH: ShellExecuteW(h, L"open", L"https://developer.spotify.com/dashboard", nullptr, nullptr, SW_SHOWNORMAL); break;
        case ID_COPY:
            if (OpenClipboard(h)) {
                EmptyClipboard();
                std::wstring s = widen(kRedirectUri);
                HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
                memcpy(GlobalLock(mem), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(mem);
                SetClipboardData(CF_UNICODETEXT, mem);
                CloseClipboard();
                setStatus(L"Redirect URI copied. Paste it into your Spotify app's settings.");
            }
            break;
        case ID_CONNECT: onConnect(); break;
        case ID_SD: onSaveToSd(); break;
        case ID_SAVE: onSaveFile(); break;
        case ID_NEWQR: startHandoff(); break;
        case ID_NET:
            g.ips = lanAddresses();
            if (!g.ips.empty()) g.ipIndex = (g.ipIndex + 1) % g.ips.size();
            startHandoff();
            break;
        case ID_REVOKE:
            MessageBoxW(h, L"To disconnect Waveline from your account:\n\n"
                           L"1. Go to spotify.com/account/apps (opens now)\n"
                           L"2. Find your Waveline app and click \"Remove access\".\n\n"
                           L"The 3DS stops working with your account immediately. On the 3DS you can also use "
                           L"Settings \u2192 Spotify account \u2192 Disconnect.",
                        L"Revoke access", MB_OK | MB_ICONINFORMATION);
            ShellExecuteW(h, L"open", L"https://www.spotify.com/account/apps/", nullptr, nullptr, SW_SHOWNORMAL);
            break;
        case ID_HELP: showHelp(); break;
        case ID_CLIENT:
            if (HIWORD(wp) == EN_CHANGE) InvalidateRect(h, nullptr, FALSE);
            break;
        }
        return 0;
    case WM_APP_STATUS: {
        std::unique_ptr<std::wstring> s((std::wstring*)lp);
        setStatus(*s);
        return 0;
    }
    case WM_APP_DONE: {
        std::unique_ptr<Account> acc((Account*)wp);
        std::unique_ptr<std::wstring> err((std::wstring*)lp);
        if (g.worker.joinable()) g.worker.join();
        SetWindowTextW(g.btn[ID_CONNECT - 100], L"CONNECT SPOTIFY");
        if (acc) {
            g.account = *acc;
            SecureZeroMemory(&acc->refreshToken[0], acc->refreshToken.size());
            g.stage = AppState::Connected;
            std::wstring cid = widen(g.account.clientId);
            RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Waveline Setup", L"ClientId", REG_SZ, cid.c_str(),
                            (DWORD)((cid.size() + 1) * sizeof(wchar_t)));
            startHandoff();
            SetForegroundWindow(h);
        } else {
            g.stage = AppState::Start;
            setStatus(*err, true);
            if (err->size() > 80) MessageBoxW(h, err->c_str(), L"Couldn't connect", MB_OK | MB_ICONWARNING);
        }
        layout();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(560);
        mm->ptMinTrackSize.y = S(760);
        return 0;
    }
    case WM_DESTROY:
        g.cancel = true;
        g.server.stop();
        if (g.worker.joinable()) g.worker.join();
        if (!g.account.refreshToken.empty()) SecureZeroMemory(&g.account.refreshToken[0], g.account.refreshToken.size());
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---- command-line test modes (used by the build's automated checks) ------------------------------
int selfTest(const wchar_t* outPath)
{
    FILE* f = _wfopen(outPath, L"wb");
    if (!f) return 2;
    int fails = 0;
    auto check = [&](bool ok, const char* what) { fprintf(f, "%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) fails++; };
    // RFC 7636 Appendix B test vector
    check(pkceChallenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk") == "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM",
          "PKCE S256 challenge (RFC 7636 vector)");
    check(randomUrlSafe(64).size() == 86, "PKCE verifier length");
    // AES-256-GCM known-answer: NIST GCM test case 14 (256-bit zero key, zero IV, 16 zero bytes)
    uint8_t key[32] = {0}, iv[12] = {0};
    std::string ct;
    bool ok = aesGcmEncrypt(key, iv, "", std::string(16, '\0'), ct);
    std::string hexs;
    for (unsigned char c : ct) { char b[3]; snprintf(b, 3, "%02x", c); hexs += b; }
    check(ok && hexs == "cea7403d4d606b6e074ec5d3baf39d18d0d1c8a799996bf0265b98b5d48ab919", "AES-256-GCM (NIST test case 14)");
    check(jsonGetString("{\"a\":1,\"display_name\" : \"Tim \\u00e9\"}", "display_name") == "Tim \xC3\xA9", "JSON extract");
    qrcodegen::QrCode q = qrcodegen::QrCode::encodeText("S3DS1;192.168.1.2:47830;AAAAAAAAAAAAAAAAAAAAAA;"
                                                       "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", qrcodegen::QrCode::Ecc::MEDIUM);
    check(q.getSize() > 21, "QR encode");
    Account a{"0123456789abcdef0123456789abcdef", "rt", "Tester", "u"};
    check(configJson(a).find("\"refresh_token\": \"rt\"") != std::string::npos, "config.json format");
    fprintf(f, "%s\n", fails ? "SELFTEST FAILED" : "SELFTEST OK");
    fclose(f);
    return fails ? 1 : 0;
}

int handoffTest(const wchar_t* ip, const wchar_t* outPath)
{
    // Serves a dummy login through the real handoff server so the 3DS-side
    // decoder can be verified against this implementation.
    Account a{"0123456789abcdef0123456789abcdef", "AQD-handoff-test-token", "Handoff Tester", "u"};
    HandoffServer srv;
    HandoffInfo info;
    std::wstring err;
    FILE* f = _wfopen(outPath, L"wb");
    if (!f) return 2;
    if (!srv.start(a, narrow(ip), info, err)) { fprintf(f, "ERROR %s\n", narrow(err).c_str()); fclose(f); return 1; }
    fprintf(f, "%s\n", info.qrText.c_str());
    fflush(f);
    for (int i = 0; i < 600 && !srv.delivered(); i++) Sleep(100);
    fprintf(f, srv.delivered() ? "DELIVERED\n" : "TIMEOUT\n");
    fclose(f);
    Sleep(3000);   // keep serving so a repeated request can be checked for 410 Gone
    srv.stop();
    return srv.delivered() ? 0 : 1;
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc >= 3 && wcscmp(argv[1], L"--selftest") == 0) return selfTest(argv[2]);
    if (argc >= 4 && wcscmp(argv[1], L"--handoff-test") == 0) return handoffTest(argv[2], argv[3]);

    SetProcessDPIAware();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0);
    wc.lpszClassName = L"WavelineSetup";
    RegisterClassExW(&wc);
    HDC dc = GetDC(nullptr);
    float dpi = GetDeviceCaps(dc, LOGPIXELSY) / 96.0f;
    ReleaseDC(nullptr, dc);
    RECT r = {0, 0, (int)(600 * dpi), (int)(716 * dpi)};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND h = CreateWindowExW(0, wc.lpszClassName, L"Waveline Setup", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    ShowWindow(h, show);
    UpdateWindow(h);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        if (!IsDialogMessageW(h, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    CoUninitialize();
    return 0;
}
