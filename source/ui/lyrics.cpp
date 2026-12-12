// Waveline - synchronized lyrics screen
//
// Top screen: large karaoke-style view that smoothly follows playback; the line being
// sung lights up word by word (real word timings when the lyrics have them, else estimated).
// Bottom screen: the full lyric sheet; drag to browse, tap a timestamped line
// to seek Spotify to it, FOLLOW snaps back to the live line.
#include "app.h"
#include "core/settings.h"
#include "core/util.h"
#include "ui/widgets.h"

#include <3ds.h>
#include <algorithm>
#include <cmath>

namespace app {
namespace {

using namespace ui;

class LyricsScreen : public Screen {
public:
    const char* id() const override { return "lyrics"; }
    bool miniPlayer() const override { return false; }
    bool fastPolling() const override { return true; }
    bool handlesLyricsKey() const override { return false; }

    LyricsScreen()
    {
        list_.y = HEADER_H + 26;
        list_.h = SCREEN_H - list_.y - 44;
        list_.rowH = 24;
    }

    void onEnter() override
    {
        App& a = App::get();
        if (a.player.st.hasPlayback) a.lyrics.request(a.player.st.track);
    }

    void update(input::State& in, float dt) override
    {
        in_ = &in;
        App& a = App::get();
        const auto& L = a.lyrics.current;
        if (in.action(input::Action::Back)) { a.pop(); return; }
        if (a.player.st.hasPlayback && !a.lyrics.isFor(a.player.trackId()) && !a.lyrics.loading)
            a.lyrics.request(a.player.st.track);

        bool ready = a.lyrics.isFor(a.player.trackId());
        updateBreak(ready && !a.lyrics.loading, dt);
        // One font for the whole song, so it never switches between lines: the bold font
        // only when it can draw every line.
        std::string key = ready ? L.trackId + "|" + L.source + "|" + std::to_string(L.lines.size()) : "";
        if (key != fontFor_) {
            fontFor_ = key;
            songBold_ = ready;
            for (const auto& l : L.lines)
                if (!lyricsFontCovers(l.text)) { songBold_ = false; break; }
        }
        list_.count = ready ? (int)L.lines.size() : 0;
        float before = list_.scroll;
        auto ev = list_.update(in, dt, false);
        if (fabsf(list_.scroll - before) > 0.5f && in.touch.down && in.touch.moved) follow_ = false;

        // Circle pad / D-pad scroll the sheet manually
        int dy = 0;
        if (in.keyRepeat(KEY_DUP) || in.circleY > 40) dy = -1;
        if (in.keyRepeat(KEY_DDOWN) || in.circleY < -40) dy = 1;
        if (dy && list_.count > 0) {
            follow_ = false;
            manualLine_ = std::max(0, std::min(list_.count - 1, centerLine() + dy));
            list_.ensureVisible(manualLine_);
        }
        if (in.action(input::Action::Select)) {
            if (!follow_) follow_ = true;
            else a.player.togglePlay();
        }
        if (in.keyRepeat(KEY_DLEFT)) a.player.seekRelative(-5000);
        if (in.keyRepeat(KEY_DRIGHT)) a.player.seekRelative(5000);

        if (ev.tapped >= 0 && ready && L.synced()) {
            const auto& line = L.lines[ev.tapped];
            if (line.timeMs >= 0) {
                a.player.seek(line.timeMs + Settings::get().lyricsOffsetMs);
                follow_ = true;
            }
        }

        // auto-follow
        int cur = currentLine();
        if (follow_ && ready && L.synced() && cur >= 0) {
            float target = list_.headerH + cur * list_.rowH - list_.h / 2 + list_.rowH / 2;
            target = std::max(0.f, std::min(list_.maxScroll(), target));
            list_.scroll += (target - list_.scroll) * std::min(1.f, dt * 6);
            list_.vel = 0;
        }
        // top screen smooth scroll towards focus line
        int focus = follow_ ? cur : centerLine();
        if (focus < 0) focus = 0;
        topTarget_ = (float)focus;
        float k = Settings::get().animations ? std::min(1.f, dt * 4) : 1.f;   // glide between lines
        topScroll_ += (topTarget_ - topScroll_) * k;
    }

    void drawTop() override
    {
        const Theme& t = theme();
        App& a = App::get();
        const auto& L = a.lyrics.current;
        backdropTop();
        statusBarTop();
        const auto& tr = a.player.st.track;
        // compact track header
        if (a.player.st.hasPlayback) {
            const art::Image* im = art::get(tr.images.best(64), art::Size::Small);
            artwork(im, 14, 6, 26, 1, tr.albumId);
            text(tr.name, 48, 5, S, t.text, Left, 260);
            text(tr.artistLine(), 48, 19, XS, t.textDim, Left, 260);
        }
        float y0 = 40, h = SCREEN_H - y0;
        if (!a.player.st.hasPlayback) { centerMsg("Nothing is playing", "Start a song to see its lyrics."); return; }
        if (tr.isEpisode) { centerMsg("Podcast episode", "Lyrics are only available for songs."); return; }
        if (!a.lyrics.isFor(a.player.trackId()) || a.lyrics.loading) {
            spinner(TOP_W / 2, 120, 12, t.accent);
            text("Finding lyrics\xE2\x80\xA6", TOP_W / 2, 142, S, t.textDim, Center);
            return;
        }
        switch (L.status) {
        case lyrics::Status::NotFound: centerMsg("No lyrics found", "LRCLIB doesn't have lyrics for this song yet."); return;
        case lyrics::Status::Instrumental: centerMsg("\xE2\x99\xAA  Instrumental  \xE2\x99\xAA", "Enjoy the music."); return;
        case lyrics::Status::Error: centerMsg("Couldn't load lyrics", L.error + " Press B, then Y to retry."); return;
        default: break;
        }

        float scale = Settings::get().lyricsSize == 0 ? 0.72f : Settings::get().lyricsSize == 1 ? 0.86f : 1.0f;
        float lh = fontGetInfo(nullptr)->lineFeed * scale;
        int cur = currentLine();
        bool synced = L.synced();
        float centerY = y0 + h * 0.42f;
        int base = (int)floorf(topScroll_);
        float frac = topScroll_ - base;
        // lines above
        float gap = 6;
        // measure heights of wrapped lines lazily around the focus
        auto textH = [&](int i) -> float {
            LyricsFont f(bold());
            const auto& w = wrap(L.lines[i].text.empty() ? " " : L.lines[i].text, scale, 360);
            return w.size() * lh;
        };
        // While a break follows a sung line, the dots open up a space under it.
        float dotsH = kDotsH * breakAnim_;
        auto hasDotsUnder = [&](int i) { return i == breakAfter_ && !L.lines[i].text.empty(); };
        auto heightOf = [&](int i) -> float { return textH(i) + gap + (hasDotsUnder(i) ? dotsH : 0.f); };
        auto drawAt = [&](int i, float ly) {
            drawLine(i, ly, scale, lh, cur, synced);
            if (hasDotsUnder(i)) drawDots(TOP_W / 2, ly + textH(i) + dotsH / 2);
            if (i == 0 && breakAfter_ == -1) drawDots(TOP_W / 2, ly - dotsH / 2 - gap / 2);   // intro
        };
        // position of line `base` top so that focus line (with fraction) is centred
        float baseH = base < (int)L.lines.size() ? heightOf(base) : lh;
        float y = centerY - baseH / 2 - frac * baseH;
        if (breakAfter_ == -1) y += dotsH / 2;   // keep the intro dots and first line centred
        // draw downwards
        float yy = y;
        for (int i = base; i < (int)L.lines.size() && yy < SCREEN_H + 10; i++) {
            drawAt(i, yy);
            yy += heightOf(i);
        }
        // draw upwards
        yy = y;
        for (int i = base - 1; i >= 0 && yy > y0 - 60; i--) {
            yy -= heightOf(i);
            drawAt(i, yy);
        }
        // fade edges
        uint32_t edge = mix(t.bg, dynamicTint(), 0.5f);
        rectGrad(0, y0 - 4, TOP_W, 36, edge, withAlpha(edge, 0));
        rectGrad(0, SCREEN_H - 30, TOP_W, 30, withAlpha(t.bg, 0), t.bg);
        if (!synced) text("Unsynced lyrics", TOP_W - 12, SCREEN_H - 16, XS, t.textFaint, Right);
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        App& a = App::get();
        input::State* in = in_;
        in_ = nullptr;
        const auto& L = a.lyrics.current;
        backdropBottom();
        bool ready = a.lyrics.isFor(a.player.trackId()) && !a.lyrics.loading;
        int cur = currentLine();

        if (ready && !L.lines.empty()) {
            list_.count = (int)L.lines.size();
            list_.draw([&](int i, float x, float y, float w, float h, bool) {
                const auto& ln = L.lines[i];
                bool isCur = i == cur;
                bool past = L.synced() && cur >= 0 && i < cur;
                uint32_t c = isCur ? t.text : past ? withAlpha(t.textDim, 0.7f) : t.textDim;
                if (isCur) rrect(x + 6, y + 1, w - 12, h - 2, 6, withAlpha(t.accent, 0.22f));
                std::string s = ln.text.empty() ? "\xE2\x99\xAA" : ln.text;
                if (L.synced() && ln.timeMs >= 0)
                    text(util::formatDuration(ln.timeMs), x + 12, y + 5, XS, isCur ? t.accent : t.textFaint);
                text(s, x + (L.synced() ? 50 : 14), y + 4, S, c, Left, w - (L.synced() ? 62 : 26));
            });
        } else if (!a.player.st.hasPlayback) {
            emptyState(Icon::Lyrics, "No song playing", "Lyrics appear here when music is playing.", 130);
        } else if (!ready) {
            loadingState("Searching LRCLIB\xE2\x80\xA6", 130);
        } else {
            emptyState(Icon::Lyrics, L.status == lyrics::Status::Instrumental ? "Instrumental" : "No lyrics",
                       L.status == lyrics::Status::Error ? L.error : "Nothing to show for this track.", 130);
            if (L.status == lyrics::Status::Error && button("Retry", 120, 170, 80, 26, in)) a.lyrics.request(a.player.st.track, true);
        }

        // header + follow
        if (header("Lyrics", true, in)) { a.pop(); return; }
        rectGrad(0, HEADER_H, BOT_W, 26, t.bg2, withAlpha(t.bg2, 0));
        if (ready && L.synced()) {
            bool f = follow_;
            float bx = BOT_W - 86, by = 4;
            pill(bx, by, 78, 22, f ? t.accent : t.surface2);
            icon(Icon::Refresh, bx + 14, by + 11, 10, f ? t.onAccent : t.text);
            text("FOLLOW", bx + 26, by + 5, XS, f ? t.onAccent : t.text);
            if (in && in->tapIn((int)bx, 0, 80, (int)HEADER_H)) follow_ = !follow_;
            text("Tap a line to jump there", 12, HEADER_H + 4, XS, t.textFaint);
        } else if (ready && L.status == lyrics::Status::Plain) {
            text("These lyrics aren't time-synced", 12, HEADER_H + 4, XS, t.textFaint);
        }
        if (ready && !L.source.empty()) text("via " + L.source, BOT_W - 10, HEADER_H + 4, XS, t.textFaint, Right);

        // compact transport
        float y = SCREEN_H - 44;
        rectGrad(0, y, BOT_W, 44, withAlpha(t.surface, 0.0f), t.surface);
        PlayerModel& p = a.player;
        float frac = p.st.track.durationMs > 0 ? (float)p.progress() / p.st.track.durationMs : 0;
        progressBar(12, y + 6, BOT_W - 24, 3, frac, t.accent, withAlpha(t.text, 0.15f));
        float cy = y + 26;
        if (iconButton(Icon::Prev, 110, cy, 14, in, 0, t.text, p.st.hasPlayback)) p.previous();
        if (iconButton(p.st.isPlaying ? Icon::Pause : Icon::Play, 160, cy, 15, in, t.text, t.bg)) p.togglePlay();
        if (iconButton(Icon::Next, 210, cy, 14, in, 0, t.text, p.st.hasPlayback && p.st.canSkipNext)) p.next();
        text(util::formatDuration(p.progress()), 14, cy - 7, XS, t.textDim);
        text(util::formatDuration(p.st.track.durationMs), BOT_W - 14, cy - 7, XS, t.textDim, Right);
    }

private:
    int currentLine() const
    {
        App& a = App::get();
        if (!a.lyrics.isFor(a.player.trackId())) return -1;
        return a.lyrics.current.lineAt(a.player.progress() - Settings::get().lyricsOffsetMs);
    }

    int centerLine() const
    {
        if (list_.count <= 0) return 0;
        int i = (int)((list_.scroll + list_.h / 2 - list_.headerH) / list_.rowH);
        return std::max(0, std::min(list_.count - 1, i));
    }

    void drawLine(int i, float y, float scale, float lh, int cur, bool synced)
    {
        const Theme& t = theme();
        const auto& L = App::get().lyrics.current;
        const std::string& s = L.lines[i].text;
        LyricsFont font(bold());
        bool pausedAfter = inBreak_ && i == brk_.after;   // sung already: the dots are up next
        bool isCur = synced && i == cur && !pausedAfter;
        bool past = synced && cur >= 0 && (i < cur || pausedAfter);
        uint32_t c;
        if (!synced) c = t.text;
        else if (isCur) c = t.text;
        else if (past) c = withAlpha(t.text, Settings::get().lyricsDimPast ? 0.32f : 0.6f);
        else c = withAlpha(t.text, 0.5f);
        if (s.empty()) {
            if (i == breakAfter_) drawDots(TOP_W / 2, y + lh / 2);   // a blank line marks the break
            return;
        }
        const auto& lines = wrap(s, scale, 360);
        if (isCur && Settings::get().lyricsWordSync && drawWords(L.lines[i], lines, y, scale, lh)) return;
        for (size_t k = 0; k < lines.size(); k++) {
            if (isCur) textScaled(lines[k], TOP_W / 2 + 1, y + k * lh + 1, scale, withAlpha(t.accent, 0.45f), Center);
            textScaled(lines[k], TOP_W / 2, y + k * lh, scale, c, Center);
        }
    }

    // The line being sung, word by word: each word brightens and lifts slightly while it
    // is sung, like a karaoke sweep. `rows` is the line as wrap() laid it out; returns false
    // (caller draws the plain line) if the words can't be matched to those rows.
    bool bold() const { return Settings::get().lyricsBoldFont && songBold_; }

    // ---- breaks: Apple-Music-style waiting dots -----------------------------------------
    static constexpr float kDotsH = 34;

    void updateBreak(bool ready, float dt)
    {
        App& a = App::get();
        const auto& L = a.lyrics.current;
        int pos = a.player.progress() - Settings::get().lyricsOffsetMs;
        lyrics::Break b;
        inBreak_ = ready && L.synced() && lyrics::findBreak(L.lines, pos, b);
        if (inBreak_) {
            if (b.after != breakAfter_) breakAnim_ = 0;   // a new break opens from nothing
            brk_ = b;
            breakAfter_ = b.after;
        }
        float target = inBreak_ ? 1.f : 0.f;
        breakAnim_ = Settings::get().animations ? breakAnim_ + (target - breakAnim_) * std::min(1.f, dt * 6) : target;
        if (!inBreak_ && breakAnim_ < 0.02f) breakAfter_ = -2;
        if (!ready) { breakAfter_ = -2; breakAnim_ = 0; }
    }

    // Three dots that fill in one by one over the break and gently breathe, then shrink
    // away just before the singing starts again.
    void drawDots(float cx, float cy)
    {
        if (!inBreak_ || breakAnim_ <= 0.01f) return;   // after the break only the gap closes
        const Theme& t = theme();
        App& a = App::get();
        int pos = a.player.progress() - Settings::get().lyricsOffsetMs;
        int len = std::max(1, brk_.endMs - brk_.startMs);
        float prog = std::max(0.f, std::min(1.f, (float)(pos - brk_.startMs) / len));
        float size = breakAnim_;
        size *= std::max(0.f, std::min(1.f, (brk_.endMs - pos) / 450.f));
        bool anim = Settings::get().animations;
        float breathe = anim ? 1.f + 0.14f * sinf(ui::time() * 3.4f) : 1.f;
        for (int k = 0; k < 3; k++) {
            float fill = std::max(0.f, std::min(1.f, prog * 3 - k));
            float x = cx + (k - 1) * 16 * (0.6f + 0.4f * size);
            float r = 4.6f * size * breathe;
            if (r < 0.3f) continue;
            if (fill > 0) circle(x, cy, r + 2.5f * fill, withAlpha(t.accent, 0.22f * fill * breakAnim_));
            circle(x, cy, r, withAlpha(t.text, (0.3f + 0.7f * fill) * breakAnim_));
        }
    }

    bool drawWords(const lyrics::Line& line, const std::vector<std::string>& rows, float y, float scale, float lh)
    {
        const Theme& t = theme();
        if (line.words.empty()) return false;
        int pos = App::get().player.progress() - Settings::get().lyricsOffsetMs;
        float space = textWidthScaled("a a", scale) - textWidthScaled("aa", scale);
        uint32_t dim = withAlpha(t.text, 0.42f);
        size_t wi = 0;
        // Match first, so a mismatch never leaves a half-drawn line.
        std::vector<std::vector<std::string>> tokens;
        for (const auto& r : rows) {
            tokens.emplace_back();
            size_t a = 0;
            while (a < r.size()) {
                size_t b = r.find(' ', a);
                if (b == std::string::npos) b = r.size();
                if (b > a) tokens.back().push_back(r.substr(a, b - a));
                a = b + 1;
            }
            for (const auto& tok : tokens.back()) {
                if (wi >= line.words.size() || line.words[wi].text != tok) return false;
                wi++;
            }
        }
        if (wi != line.words.size()) return false;
        wi = 0;
        for (size_t k = 0; k < rows.size(); k++) {
            float rowW = textWidthScaled(rows[k], scale);
            float x = TOP_W / 2 - rowW / 2;
            for (const auto& tok : tokens[k]) {
                const lyrics::Word& w = line.words[wi++];
                float p = w.endMs > w.startMs ? (float)(pos - w.startMs) / (w.endMs - w.startMs) : (pos >= w.startMs ? 1.f : 0.f);
                p = std::max(0.f, std::min(1.f, p));
                if (!Settings::get().animations) p = p > 0 ? 1.f : 0.f;
                float ww = textWidthScaled(tok, scale);
                drawSweep(tok, x, y + k * lh, scale, p, w.endMs - w.startMs, dim);
                x += ww + space;
            }
        }
        return true;
    }

    // One word, filled left to right over the time it is sung: a quick word lights up almost
    // at once, a held note or riff sweeps slowly across its letters. p is 0..1 through the word.
    void drawSweep(const std::string& tok, float x, float y, float scale, float p, int durMs, uint32_t dim)
    {
        const Theme& t = theme();
        // A long held word swells a little and glows brighter while it is sung.
        float held = std::min(1.f, std::max(0.f, (durMs - 700) / 1500.f));
        if (p <= 0.f) { textScaled(tok, x, y, scale, dim, Left); return; }
        if (p >= 1.f) {
            float ly = y - 2.f - 1.5f * held;
            textScaled(tok, x + 1, ly + 1, scale, withAlpha(t.accent, 0.5f + 0.35f * held), Left);
            textScaled(tok, x, ly, scale, t.text, Left);
            return;
        }
        // Split into UTF-8 characters so accented letters stay whole.
        std::vector<size_t> starts;
        for (size_t i = 0; i < tok.size(); i++)
            if ((tok[i] & 0xC0) != 0x80) starts.push_back(i);
        starts.push_back(tok.size());
        int n = (int)starts.size() - 1;
        float fill = p * n;   // how many letters are lit; the edge is soft, one letter wide
        for (int j = 0; j < n; j++) {
            std::string ch = tok.substr(starts[j], starts[j + 1] - starts[j]);
            float cx = x + (j ? textWidthScaled(tok.substr(0, starts[j]), scale) : 0.f);
            float b = std::max(0.f, std::min(1.f, fill - j));
            float cy = y - 2.f * b - 1.5f * held * b;
            if (b > 0) textScaled(ch, cx + 1, cy + 1, scale, withAlpha(t.accent, (0.5f + 0.35f * held) * b), Left);
            textScaled(ch, cx, cy, scale, mix(dim, t.text, b), Left);
        }
    }
    void centerMsg(const std::string& title, const std::string& body)
    {
        const Theme& t = theme();
        icon(Icon::Lyrics, TOP_W / 2, 96, 34, withAlpha(t.text, 0.6f));
        text(title, TOP_W / 2, 126, L, t.text, Center, 380);
        const auto& lines = wrap(body, textScale(S), 360, 3);
        for (size_t i = 0; i < lines.size(); i++) text(lines[i], TOP_W / 2, 154 + i * lineHeight(S), S, t.textDim, Center);
    }

    input::State* in_ = nullptr;
    ListView list_;
    bool follow_ = true;
    int manualLine_ = 0;
    float topScroll_ = 0, topTarget_ = 0;
    lyrics::Break brk_;
    bool inBreak_ = false;
    int breakAfter_ = -2;       // line the dots sit under (-1: intro), -2: none
    float breakAnim_ = 0;       // 0..1, dots opening and closing
    std::string fontFor_;       // which lyrics songBold_ was worked out for
    bool songBold_ = false;
};

} // namespace

std::unique_ptr<Screen> makeLyrics() { return std::unique_ptr<Screen>(new LyricsScreen()); }

} // namespace app
