// Waveline - global search
#include "app.h"
#include "core/settings.h"
#include "core/util.h"
#include "networking/network.h"
#include "ui/widgets.h"

#include <3ds.h>

namespace app {
namespace {

using namespace ui;
using namespace spotify;

enum Cat { Songs = 0, Artists, Albums, Playlists, CatCount };
const int kTypeFor[CatCount] = {api::kTracks, api::kArtists, api::kAlbums, api::kPlaylists};

struct CatState {
    std::vector<Track> tracks;
    std::vector<Artist> artists;
    std::vector<Album> albums;
    std::vector<Playlist> playlists;
    int total = -1;
    int nextOffset = 0;
    bool loading = false;
    ApiError error;
    ListView list;
    size_t count(Cat c) const
    {
        switch (c) {
        case Songs: return tracks.size();
        case Artists: return artists.size();
        case Albums: return albums.size();
        default: return playlists.size();
        }
    }
};

class SearchScreen : public Screen {
public:
    const char* id() const override { return "search"; }
    bool handlesSearchKey() const override { return true; }

    SearchScreen()
    {
        for (auto& c : cats_) {
            c.list.y = 88;
            c.list.h = SCREEN_H - 88 - MINI_H;
            c.list.rowH = 40;
            c.list.footerH = 28;
        }
        history_.y = 88;
        history_.h = SCREEN_H - 88 - MINI_H;
        history_.rowH = 32;
    }

    void onEnter() override { openKeyboardNextFrame_ = true; }

    void update(input::State& in, float dt) override
    {
        in_ = &in;
        if (openKeyboardNextFrame_) {
            openKeyboardNextFrame_ = false;
            openKeyboard();
            return;
        }
        if (in.action(input::Action::Back)) { App::get().pop(); return; }
        if (in.action(input::Action::Search)) { openKeyboard(); return; }
        if (in.key(KEY_ZL) && input::Controls::get().binding(input::Action::VolumeDown) != KEY_ZL) switchCat((cat_ + CatCount - 1) % CatCount);

        if (query_.empty()) {
            const auto& h = SearchHistory::get().items();
            history_.count = (int)h.size();
            auto ev = history_.update(in, dt);
            int pick = ev.tapped >= 0 ? ev.tapped : ev.activated;
            if (pick >= 0 && pick < (int)h.size()) {
                if (ev.tapped >= 0 && ev.tapX > BOT_W - 40) {
                    SearchHistory::get().remove(h[pick]);
                } else {
                    std::string q = h[pick];
                    runSearch(q);
                }
            }
            return;
        }

        CatState& c = cats_[cat_];
        c.list.count = (int)c.count((Cat)cat_);
        auto ev = c.list.update(in, dt);
        int pick = ev.tapped >= 0 ? ev.tapped : ev.activated;
        if (pick >= 0) openItem(pick, ev.tapped >= 0 && ev.tapX > BOT_W - 36);
        if (ev.longPressed >= 0) openItem(ev.longPressed, false, true);
        if (ev.footerTapped && c.error.kind != ErrKind::None) loadMore(cat_);
        if (c.list.nearEnd(3) && !c.loading && c.nextOffset >= 0 && c.error.kind == ErrKind::None &&
            c.count((Cat)cat_) > 0)
            loadMore(cat_);
    }

    void drawTop() override
    {
        if (query_.empty()) { nowPlayingTop(false); return; }
        CatState& c = cats_[cat_];
        int i = c.list.sel;
        if (i < 0 || i >= (int)c.count((Cat)cat_) || !c.list.focus) {
            if (cat_ == Songs && !c.tracks.empty()) i = 0;
            else { nowPlayingTop(false); return; }
            if (!c.list.focus) { nowPlayingTop(false); return; }
        }
        switch (cat_) {
        case Songs: {
            const Track& t = c.tracks[i];
            detailTop(t.images.best(300), t.albumId, "SONG", t.name,
                      {t.artistLine(), t.albumName, util::formatDuration(t.durationMs) + (t.explicitContent ? "  \xC2\xB7  Explicit" : ""),
                       "", "A: options   Hold: play now"});
            break;
        }
        case Artists: {
            const Artist& a = c.artists[i];
            std::string genres = util::joinNames(std::vector<std::string>(a.genres.begin(), a.genres.begin() + std::min<size_t>(3, a.genres.size())));
            detailTop(a.images.best(300), a.id, "ARTIST", a.name, {genres}, true);
            break;
        }
        case Albums: {
            const Album& a = c.albums[i];
            detailTop(a.images.best(300), a.id, a.albumType == "single" ? "SINGLE" : "ALBUM", a.name,
                      {a.artistLine(), a.year() + util::printf("  \xC2\xB7  %d tracks", a.totalTracks)});
            break;
        }
        default: {
            const Playlist& p = c.playlists[i];
            detailTop(p.images.best(300), p.id, "PLAYLIST", p.name,
                      {"by " + p.ownerName, p.totalTracks >= 0 ? util::printf("%d tracks", p.totalTracks) : ""});
        }
        }
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        App& a = App::get();
        input::State* in = in_;
        in_ = nullptr;
        backdropBottom();

        // --- list area first (header/search bar are painted over it)
        if (query_.empty()) drawHistory(in);
        else drawResults(in);

        rectGrad(0, 0, BOT_W, 88, t.bg2, mix(t.bg2, t.bg, 0.5f));
        if (header("Search", true, in)) { a.pop(); return; }
        if (!query_.empty() && headerButton(0, Icon::Close, in)) { clearQuery(); return; }

        // search field
        bool held = in && in->heldIn(10, 34, 300, 24);
        pill(10, 34, 300, 24, held ? t.surfaceHi : t.surface2);
        icon(Icon::Search, 26, 46, 12, t.textDim);
        if (query_.empty()) text("What do you want to hear?", 40, 39, S, t.textDim, Left, 260);
        else text(query_, 40, 39, S, t.text, Left, 260);
        if (in && in->tapIn(10, 34, 300, 24)) { openKeyboard(); return; }

        if (!query_.empty()) {
            int tab = tabs({"Songs", "Artists", "Albums", "Playlists"}, cat_, 10, 62, 300, 22, in);
            if (tab >= 0) switchCat(tab);
        } else {
            text("Recent searches", 12, 66, S, t.text);
            if (!SearchHistory::get().items().empty()) {
                if (button("Clear", 252, 64, 58, 20, in, false)) SearchHistory::get().clear();
            }
        }
        if (ui::miniPlayer(in)) a.goPlayer();
    }

private:
    void drawHistory(input::State*)
    {
        const Theme& t = theme();
        const auto& h = SearchHistory::get().items();
        if (h.empty()) {
            emptyState(Icon::Search, "Find any song", "Search Spotify's whole catalogue. Press X or tap the bar to type.", 150);
            return;
        }
        history_.count = (int)h.size();
        history_.draw([&](int i, float x, float y, float w, float rh, bool sel) {
            if (sel) rrect(x + 4, y + 1, w - 8, rh - 2, 8, withAlpha(t.text, 0.08f));
            icon(Icon::Clock, x + 20, y + rh / 2, 12, t.textDim);
            text(h[i], x + 38, y + rh / 2 - lineHeight(S) / 2, S, t.text, Left, w - 90);
            icon(Icon::Close, x + w - 22, y + rh / 2, 9, t.textFaint);
        });
    }

    void drawResults(input::State*)
    {
        const Theme& t = theme();
        CatState& c = cats_[cat_];
        const std::string& playingId = App::get().player.trackId();
        if (c.count((Cat)cat_) == 0) {
            if (c.loading) loadingState("Searching Spotify\xE2\x80\xA6", 150);
            else if (c.error.kind != ErrKind::None) emptyState(Icon::WifiOff, "Search failed", describe(c.error), 156);
            else if (c.total == 0) emptyState(Icon::Search, "No results", "Try different words or check the spelling.", 156);
            return;
        }
        c.list.count = (int)c.count((Cat)cat_);
        c.list.draw(
            [&](int i, float x, float y, float w, float h, bool sel) {
                switch (cat_) {
                case Songs: {
                    const Track& tr = c.tracks[i];
                    trackRow(x, y, w, h, tr.name, tr.artistLine() + "  \xC2\xB7  " + tr.albumName, tr.images.best(64), sel,
                             tr.id == playingId, util::formatDuration(tr.durationMs));
                    break;
                }
                case Artists: {
                    const Artist& ar = c.artists[i];
                    trackRow(x, y, w, h, ar.name, "Artist", ar.images.best(64), sel, false, "", false, true);
                    icon(Icon::Chevron, x + w - 16, y + h / 2, 9, t.textFaint);
                    break;
                }
                case Albums: {
                    const Album& al = c.albums[i];
                    std::string sub = (al.albumType == "single" ? "Single" : "Album") + std::string("  \xC2\xB7  ") +
                                      al.artistLine() + (al.year().empty() ? "" : "  \xC2\xB7  " + al.year());
                    trackRow(x, y, w, h, al.name, sub, al.images.best(64), sel, false, "", false);
                    icon(Icon::Chevron, x + w - 16, y + h / 2, 9, t.textFaint);
                    break;
                }
                default: {
                    const Playlist& p = c.playlists[i];
                    trackRow(x, y, w, h, p.name, "Playlist  \xC2\xB7  " + p.ownerName, p.images.best(64), sel, false, "", false);
                    icon(Icon::Chevron, x + w - 16, y + h / 2, 9, t.textFaint);
                }
                }
            },
            nullptr,
            [&](float fx, float fy) {
                if (c.loading) spinner(fx + BOT_W / 2, fy + 14, 7, t.accent);
                else if (c.error.kind != ErrKind::None) text("Couldn't load more. Tap to retry.", fx + BOT_W / 2, fy + 7, XS, t.danger, Center);
                else if (c.nextOffset < 0 && c.total > 0) text(util::printf("%d results", c.total), fx + BOT_W / 2, fy + 7, XS, t.textFaint, Center);
            });
    }

    void openKeyboard()
    {
        std::string q = query_;
        if (keyboard("Songs, artists, albums or playlists", q, SearchHistory::get().items())) runSearch(q);
    }

    void clearQuery()
    {
        query_.clear();
        gen_++;
        for (auto& c : cats_) c = CatState(), c.list.y = 88, c.list.h = SCREEN_H - 88 - MINI_H, c.list.footerH = 28;
    }

    void switchCat(int c)
    {
        cat_ = c;
        CatState& cs = cats_[cat_];
        if (!query_.empty() && cs.total < 0 && !cs.loading) loadMore(cat_);
    }

    void runSearch(const std::string& q)
    {
        std::string t = util::trim(q);
        if (t.empty()) return;
        clearQuery();
        query_ = t;
        SearchHistory::get().add(t);
        // One request fills the first page of every tab.
        int gen = gen_;
        for (auto& c : cats_) c.loading = true;
        net::submit(net::Lane::Content, [this, alive = alive_, t, gen] {
            SearchResults r;
            ApiError e;
            bool ok = api::search(t, api::kTracks | api::kArtists | api::kAlbums | api::kPlaylists, 0, r, e);
            net::postToMain([this, alive, r, e, ok, gen] {
                if (!*alive) return;
                if (gen != gen_) return;
                for (int i = 0; i < CatCount; i++) applyPage(i, r, e, ok, 0);
            });
        }, "search");
    }

    void loadMore(int cat)
    {
        CatState& c = cats_[cat];
        if (c.loading || c.nextOffset < 0) return;
        c.loading = true;
        c.error = ApiError();
        int gen = gen_, offset = c.nextOffset;
        std::string q = query_;
        net::submit(net::Lane::Content, [this, alive = alive_, q, gen, offset, cat] {
            SearchResults r;
            ApiError e;
            bool ok = api::search(q, kTypeFor[cat], offset, r, e);
            net::postToMain([this, alive, r, e, ok, gen, cat, offset] {
                if (!*alive) return;
                if (gen != gen_) return;
                applyPage(cat, r, e, ok, offset);
            });
        }, "search-more");
    }

    void applyPage(int cat, const SearchResults& r, const ApiError& e, bool ok, int offset)
    {
        CatState& c = cats_[cat];
        c.loading = false;
        if (!ok) { c.error = e; return; }
        size_t got = 0;
        switch (cat) {
        case Songs: c.tracks.insert(c.tracks.end(), r.tracks.begin(), r.tracks.end()); got = r.tracks.size(); c.total = r.totalTracks; break;
        case Artists: c.artists.insert(c.artists.end(), r.artists.begin(), r.artists.end()); got = r.artists.size(); c.total = r.totalArtists; break;
        case Albums: c.albums.insert(c.albums.end(), r.albums.begin(), r.albums.end()); got = r.albums.size(); c.total = r.totalAlbums; break;
        default: c.playlists.insert(c.playlists.end(), r.playlists.begin(), r.playlists.end()); got = r.playlists.size(); c.total = r.totalPlaylists; break;
        }
        int next = offset + api::kSearchPage;
        // Spotify caps search offsets at 1000.
        c.nextOffset = (got == 0 || next >= c.total || next >= 1000) ? -1 : next;
    }

    void openItem(int i, bool moreButton, bool playNow = false)
    {
        App& a = App::get();
        CatState& c = cats_[cat_];
        switch (cat_) {
        case Songs: {
            if (i >= (int)c.tracks.size()) return;
            const Track& t = c.tracks[i];
            if (playNow) { a.player.playTracks({t.uri}, 0); a.toast("Playing " + t.name); return; }
            a.openOverlay(makeTrackActions(t, t.albumUri, -1));
            (void)moreButton;
            break;
        }
        case Artists:
            if (i < (int)c.artists.size()) {
                if (playNow) a.player.playContext(c.artists[i].uri);
                else a.push(makeArtist(c.artists[i]));
            }
            break;
        case Albums:
            if (i < (int)c.albums.size()) {
                if (playNow) a.player.playContext(c.albums[i].uri);
                else a.push(makeAlbum(c.albums[i]));
            }
            break;
        default:
            if (i < (int)c.playlists.size()) {
                if (playNow) a.player.playContext(c.playlists[i].uri);
                else a.push(makePlaylist(c.playlists[i]));
            }
        }
    }

    input::State* in_ = nullptr;
    std::string query_;
    int cat_ = Songs;
    int gen_ = 0;
    CatState cats_[CatCount];
    ListView history_;
    bool openKeyboardNextFrame_ = false;
};

} // namespace

std::unique_ptr<Screen> makeSearch() { return std::unique_ptr<Screen>(new SearchScreen()); }

} // namespace app
