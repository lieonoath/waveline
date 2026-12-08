// Waveline - Library (playlists, albums, artists, recently played) and
// collection screens (playlist / album / Liked Songs / artist).
#include "app.h"
#include "core/util.h"
#include "networking/network.h"
#include "ui/widgets.h"

#include <3ds.h>
#include <set>

namespace app {
namespace {

using namespace ui;
using namespace spotify;

// =============================================================================
// Library
// =============================================================================
enum LibTab { TabPlaylists = 0, TabAlbums, TabArtists, TabRecent, TabCount };

class LibraryScreen : public Screen {
public:
    const char* id() const override { return "library"; }

    LibraryScreen()
    {
        for (auto& l : lists_) {
            l.y = 60;
            l.h = SCREEN_H - 60 - MINI_H;
            l.rowH = 42;
        }
    }

    void onEnter() override
    {
        for (int i = 0; i < TabCount; i++) load(i, true);
    }

    void update(input::State& in, float dt) override
    {
        in_ = &in;
        if (in.action(input::Action::Back)) {
            if (!filter_.empty()) { filter_.clear(); rebuild(); return; }
            App::get().pop();
            return;
        }
        if (in.key(KEY_DLEFT) && !lists_[tab_].focus) switchTab((tab_ + TabCount - 1) % TabCount);
        rebuild();
        ListView& l = lists_[tab_];
        l.count = (int)view_[tab_].size();
        auto ev = l.update(in, dt);
        int pick = ev.tapped >= 0 ? ev.tapped : ev.activated;
        if (pick >= 0) open(view_[tab_][pick], false);
        if (ev.longPressed >= 0) open(view_[tab_][ev.longPressed], true);
        if (l.nearEnd(4)) loadMore(tab_);
    }

    void drawTop() override
    {
        ListView& l = lists_[tab_];
        if (!l.focus || l.sel >= (int)view_[tab_].size()) { nowPlayingTop(false); return; }
        int i = view_[tab_][l.sel];
        if (tab_ == TabPlaylists) {
            if (i < 0) { detailTop("", "liked", "COLLECTION", "Liked Songs", {"Songs you've liked on Spotify"}); return; }
            const Playlist& p = playlists_[i];
            detailTop(p.images.best(300), p.id, "PLAYLIST", p.name,
                      {"by " + p.ownerName, p.totalTracks >= 0 ? util::printf("%d tracks", p.totalTracks) : "",
                       "", "A: open   Hold: play"});
        } else if (tab_ == TabAlbums) {
            const Album& a = albums_[i];
            detailTop(a.images.best(300), a.id, "ALBUM", a.name, {a.artistLine(), a.year()});
        } else if (tab_ == TabArtists) {
            const Artist& a = artists_[i];
            detailTop(a.images.best(300), a.id, "ARTIST", a.name, {}, true);
        } else {
            const Track& t = App::get().recent[i].track;
            detailTop(t.images.best(300), t.albumId, "RECENTLY PLAYED", t.name, {t.artistLine(), t.albumName});
        }
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        App& a = App::get();
        input::State* in = in_;
        in_ = nullptr;
        backdropBottom();

        ListView& l = lists_[tab_];
        const auto& v = view_[tab_];
        l.count = (int)v.size();
        if (v.empty()) {
            if (loading_[tab_]) loadingState("Loading your library\xE2\x80\xA6", 140);
            else if (error_[tab_].kind != ErrKind::None) emptyState(Icon::WifiOff, "Couldn't load", describe(error_[tab_]), 146);
            else if (!filter_.empty()) emptyState(Icon::Filter, "No matches", "Nothing in this tab matches \"" + filter_ + "\".", 146);
            else emptyState(Icon::Library, "Nothing here yet", "Save music on Spotify and it will appear here.", 146);
        } else {
            const std::string& playingCtx = a.player.st.contextUri;
            l.draw([&](int r, float x, float y, float w, float h, bool sel) {
                int i = v[r];
                switch (tab_) {
                case TabPlaylists:
                    if (i < 0) {
                        if (sel) rrect(x + 4, y + 1, w - 8, h - 2, 8, withAlpha(t.text, 0.08f));
                        float s = h - 10;
                        C2D_DrawRectangle(x + 8, y + 5, 0.5f, s, s, t.accent2, t.accent, t.accent2, t.accent);
                        icon(Icon::HeartFill, x + 8 + s / 2, y + 5 + s / 2, s * 0.45f, t.text);
                        text("Liked Songs", x + s + 18, y + 5, S, t.text);
                        text("Collection", x + s + 18, y + h / 2 + 2, XS, t.textDim);
                        icon(Icon::Chevron, x + w - 16, y + h / 2, 9, t.textFaint);
                    } else {
                        const Playlist& p = playlists_[i];
                        std::string sub = "Playlist  \xC2\xB7  " + p.ownerName;
                        if (p.totalTracks >= 0) sub += util::printf("  \xC2\xB7  %d", p.totalTracks);
                        trackRow(x, y, w, h, p.name, sub, p.images.best(64), sel, p.uri == playingCtx, "", false);
                        icon(Icon::Chevron, x + w - 16, y + h / 2, 9, t.textFaint);
                    }
                    break;
                case TabAlbums: {
                    const Album& al = albums_[i];
                    trackRow(x, y, w, h, al.name, al.artistLine(), al.images.best(64), sel, al.uri == playingCtx, "", false);
                    icon(Icon::Chevron, x + w - 16, y + h / 2, 9, t.textFaint);
                    break;
                }
                case TabArtists: {
                    const Artist& ar = artists_[i];
                    trackRow(x, y, w, h, ar.name, "Artist", ar.images.best(64), sel, false, "", false, true);
                    icon(Icon::Chevron, x + w - 16, y + h / 2, 9, t.textFaint);
                    break;
                }
                default: {
                    const PlayHistoryItem& hi = a.recent[i];
                    trackRow(x, y, w, h, hi.track.name, hi.track.artistLine(), hi.track.images.best(64), sel,
                             hi.track.id == a.player.trackId());
                }
                }
            });
        }

        rectGrad(0, 0, BOT_W, 60, t.bg2, mix(t.bg2, t.bg, 0.4f));
        if (header(filter_.empty() ? "Your Library" : "Filter: " + filter_, true, in)) { a.pop(); return; }
        if (headerButton(0, Icon::Refresh, in)) { for (int i = 0; i < TabCount; i++) load(i, false); a.toast("Refreshing library\xE2\x80\xA6"); }
        if (headerButton(1, Icon::Filter, in, !filter_.empty())) askFilter();
        int tb = tabs({"Playlists", "Albums", "Artists", "Recent"}, tab_, 10, HEADER_H + 4, 300, 22, in);
        if (tb >= 0) switchTab(tb);
        if (ui::miniPlayer(in)) a.goPlayer();
    }

private:
    void switchTab(int t)
    {
        tab_ = t;
        if (!loaded_[t] && !loading_[t]) load(t, false);
    }

    void askFilter()
    {
        std::string f = filter_;
        if (keyboard("Filter your library", f, {}, "Filter")) {
            filter_ = util::trim(f);
            dirty_ = true;
            for (auto& l : lists_) l.reset();
        }
    }

    void rebuild()
    {
        if (!dirty_ && builtRecent_ == App::get().recent.size()) return;
        dirty_ = false;
        builtRecent_ = App::get().recent.size();
        for (auto& v : view_) v.clear();
        auto match = [&](const std::string& a, const std::string& b = "") {
            return filter_.empty() || util::containsCI(a, filter_) || util::containsCI(b, filter_);
        };
        if (match("Liked Songs")) view_[TabPlaylists].push_back(-1);
        for (size_t i = 0; i < playlists_.size(); i++)
            if (match(playlists_[i].name, playlists_[i].ownerName)) view_[TabPlaylists].push_back((int)i);
        for (size_t i = 0; i < albums_.size(); i++)
            if (match(albums_[i].name, albums_[i].artistLine())) view_[TabAlbums].push_back((int)i);
        for (size_t i = 0; i < artists_.size(); i++)
            if (match(artists_[i].name)) view_[TabArtists].push_back((int)i);
        const auto& rec = App::get().recent;
        for (size_t i = 0; i < rec.size(); i++)
            if (match(rec[i].track.name, rec[i].track.artistLine())) view_[TabRecent].push_back((int)i);
    }

    void load(int tab, bool cacheFirst)
    {
        if (tab == TabRecent) {
            App::get().refreshRecent(cacheFirst);
            loaded_[tab] = true;
            return;
        }
        loading_[tab] = true;
        error_[tab] = ApiError();
        int gen = ++gen_[tab];
        net::submit(net::Lane::Content, [this, alive = alive_, tab, gen, cacheFirst] {
            for (int pass = cacheFirst ? 0 : 1; pass < 2; pass++) {
                bool cacheOnly = pass == 0;
                ApiError e;
                api::Page pg;
                std::vector<Playlist> pl;
                std::vector<Album> al;
                std::vector<Artist> ar;
                bool ok = tab == TabPlaylists ? api::myPlaylists(0, pl, pg, e, cacheOnly)
                        : tab == TabAlbums ? api::savedAlbums(0, al, pg, e, cacheOnly)
                        : api::followedArtists("", ar, pg, e, cacheOnly);
                if (cacheOnly && !ok) continue;
                net::postToMain([this, alive, tab, gen, ok, e, pg, pl, al, ar, cacheOnly] {
                    if (!*alive) return;
                    if (gen != gen_[tab]) return;
                    if (!cacheOnly) loading_[tab] = false;
                    if (!ok) { error_[tab] = e; return; }
                    loaded_[tab] = true;
                    if (tab == TabPlaylists) playlists_ = pl;
                    if (tab == TabAlbums) albums_ = al;
                    if (tab == TabArtists) artists_ = ar;
                    page_[tab] = pg;
                    dirty_ = true;
                });
            }
        }, "lib-" + std::to_string(tab));
    }

    void loadMore(int tab)
    {
        if (tab == TabRecent || loading_[tab] || page_[tab].nextOffset < 0 || !loaded_[tab]) return;
        loading_[tab] = true;
        int gen = gen_[tab];
        api::Page cur = page_[tab];
        int offset = tab == TabPlaylists ? (int)playlists_.size() : (int)albums_.size();
        net::submit(net::Lane::Content, [this, alive = alive_, tab, gen, cur, offset] {
            ApiError e;
            api::Page pg;
            std::vector<Playlist> pl;
            std::vector<Album> al;
            std::vector<Artist> ar;
            bool ok = tab == TabPlaylists ? api::myPlaylists(offset, pl, pg, e)
                    : tab == TabAlbums ? api::savedAlbums(offset, al, pg, e)
                    : api::followedArtists(cur.nextCursor, ar, pg, e);
            net::postToMain([this, alive, tab, gen, ok, e, pg, pl, al, ar] {
                if (!*alive) return;
                if (gen != gen_[tab]) return;
                loading_[tab] = false;
                if (!ok) { error_[tab] = e; page_[tab].nextOffset = -1; return; }
                playlists_.insert(playlists_.end(), pl.begin(), pl.end());
                albums_.insert(albums_.end(), al.begin(), al.end());
                artists_.insert(artists_.end(), ar.begin(), ar.end());
                page_[tab] = pg;
                dirty_ = true;
            });
        }, "lib-more");
    }

    void open(int i, bool playNow)
    {
        App& a = App::get();
        switch (tab_) {
        case TabPlaylists:
            if (i < 0) { a.push(makeLikedSongs()); return; }
            if (playNow) a.player.playContext(playlists_[i].uri);
            else a.push(makePlaylist(playlists_[i]));
            break;
        case TabAlbums:
            if (playNow) a.player.playContext(albums_[i].uri);
            else a.push(makeAlbum(albums_[i]));
            break;
        case TabArtists:
            if (playNow) a.player.playContext(artists_[i].uri);
            else a.push(makeArtist(artists_[i]));
            break;
        default: {
            const auto& h = a.recent[i];
            if (playNow) a.player.playTracks({h.track.uri}, 0);
            else a.openOverlay(makeTrackActions(h.track, h.contextUri, -1));
        }
        }
    }

    input::State* in_ = nullptr;
    int tab_ = TabPlaylists;
    ListView lists_[TabCount];
    std::vector<int> view_[TabCount];
    std::vector<Playlist> playlists_;
    std::vector<Album> albums_;
    std::vector<Artist> artists_;
    api::Page page_[TabCount];
    bool loading_[TabCount] = {};
    bool loaded_[TabCount] = {};
    ApiError error_[TabCount];
    int gen_[TabCount] = {};
    std::string filter_;
    bool dirty_ = true;
    size_t builtRecent_ = (size_t)-1;
};

// =============================================================================
// Collection: playlist / album / liked songs / artist
// =============================================================================
enum class Kind { Playlist, Album, Liked, Artist };

struct Row {
    enum Type { TrackRow, AlbumRow, Section } type;
    int index;
    std::string label;
};

class CollectionScreen : public Screen {
public:
    const char* id() const override { return "collection"; }

    CollectionScreen(Kind k, std::string id, std::string name, std::string uri, Images images, std::string sub)
        : kind_(k), cid_(std::move(id)), name_(std::move(name)), uri_(std::move(uri)), images_(std::move(images)),
          sub_(std::move(sub))
    {
        list_.y = HEADER_H;
        list_.h = SCREEN_H - HEADER_H - MINI_H;
        list_.rowH = 40;
        list_.headerH = 92;
        list_.footerH = 30;
    }

    void onEnter() override { loadFirst(); }

    void update(input::State& in, float dt) override
    {
        in_ = &in;
        App& a = App::get();
        if (in.action(input::Action::Back)) {
            if (!filter_.empty()) { filter_.clear(); dirty_ = true; return; }
            a.pop();
            return;
        }
        rebuild();
        list_.count = (int)rows_.size();
        auto ev = list_.update(in, dt);
        if (ev.headerTapped) {
            if (ev.headerTapY > 60 && ev.headerTapY < 88) {
                if (ev.headerTapX > 96 && ev.headerTapX < 186) playAll(false);
                else if (ev.headerTapX >= 190 && ev.headerTapX < 270) playAll(true);
                else if (ev.headerTapX >= 274) askFilter();
            }
        }
        int pick = ev.tapped >= 0 ? ev.tapped : ev.activated;
        if (pick >= 0 && pick < (int)rows_.size()) activate(rows_[pick], false);
        if (ev.longPressed >= 0 && ev.longPressed < (int)rows_.size()) activate(rows_[ev.longPressed], true);
        if (ev.footerTapped && error_.kind != ErrKind::None && error_.kind != ErrKind::Forbidden) loadMore();
        if (list_.nearEnd(5) && filter_.empty()) loadMore();
    }

    void drawTop() override
    {
        if (list_.focus && list_.sel < (int)rows_.size()) {
            const Row& r = rows_[list_.sel];
            if (r.type == Row::TrackRow) {
                const Track& t = tracks_[r.index];
                detailTop(t.images.best(300), t.albumId, kindLabel(), t.name,
                          {t.artistLine(), t.albumName, util::formatDuration(t.durationMs), "", "A: options   Hold: play"});
                return;
            }
            if (r.type == Row::AlbumRow) {
                const Album& al = albums_[r.index];
                detailTop(al.images.best(300), al.id, "ALBUM", al.name, {al.artistLine(), al.year()});
                return;
            }
        }
        std::vector<std::string> lines = {sub_};
        if (total_ >= 0 && kind_ != Kind::Artist) lines.push_back(util::printf("%d songs", total_));
        if (!description_.empty()) lines.push_back(description_);
        detailTop(images_.best(300), cid_.empty() ? name_ : cid_, kindLabel(), name_, lines, kind_ == Kind::Artist);
    }

    void drawBottom() override
    {
        const Theme& t = theme();
        App& a = App::get();
        input::State* in = in_;
        in_ = nullptr;
        backdropBottom();
        const std::string& playing = a.player.trackId();
        bool ctxPlaying = !uri_.empty() && a.player.st.contextUri == uri_;

        list_.count = (int)rows_.size();
        list_.draw(
            [&](int r, float x, float y, float w, float h, bool sel) {
                const Row& row = rows_[r];
                if (row.type == Row::Section) {
                    text(row.label, x + 12, y + h - 20, M, t.text);
                    return;
                }
                if (row.type == Row::AlbumRow) {
                    const Album& al = albums_[row.index];
                    trackRow(x, y, w, h, al.name, (al.albumType == "single" ? "Single" : "Album") + std::string("  \xC2\xB7  ") + al.year(),
                             al.images.best(64), sel, false, "", false);
                    icon(Icon::Chevron, x + w - 16, y + h / 2, 9, t.textFaint);
                    return;
                }
                const Track& tr = tracks_[row.index];
                std::string sub = kind_ == Kind::Album ? tr.artistLine() : tr.artistLine() + "  \xC2\xB7  " + tr.albumName;
                std::string art = kind_ == Kind::Album ? "" : tr.images.best(64);
                if (kind_ == Kind::Album) {
                    // numbered rows instead of repeated artwork
                    if (sel) rrect(x + 4, y + 1, w - 8, h - 2, 8, withAlpha(t.text, 0.08f));
                    bool isPlaying = tr.id == playing;
                    if (isPlaying) equalizer(x + 12, y + 14, 10, a.player.st.isPlaying, t.accent);
                    else text(std::to_string(tr.trackNumber > 0 ? tr.trackNumber : row.index + 1), x + 20, y + 12, S, t.textDim, Center);
                    text(tr.name, x + 40, y + 5, S, isPlaying ? t.accent : t.text, Left, w - 110);
                    text(sub, x + 40, y + h / 2 + 2, XS, t.textDim, Left, w - 110);
                    text(util::formatDuration(tr.durationMs), x + w - 34, y + h / 2 - 6, XS, t.textFaint, Right);
                    icon(Icon::More, x + w - 18, y + h / 2, 12, t.textDim);
                } else {
                    trackRow(x, y, w, h, tr.name, sub, art, sel, tr.id == playing, util::formatDuration(tr.durationMs));
                }
            },
            [&](float hx, float hy) {
                // scrolling header: artwork, title, actions
                float s = 76;
                const art::Image* im = art::get(images_.best(128), art::Size::Medium);
                if (kind_ == Kind::Liked) {
                    C2D_DrawRectangle(hx + 12, hy + 8, 0.5f, s, s, t.accent2, t.accent, t.accent2, t.accent);
                    icon(Icon::HeartFill, hx + 12 + s / 2, hy + 8 + s / 2, 30, t.text);
                } else {
                    artwork(im, hx + 12, hy + 8, s, 1, cid_);
                }
                text(name_, hx + 98, hy + 8, M, t.text, Left, 210);
                text(sub_, hx + 98, hy + 28, XS, t.textDim, Left, 210);
                if (total_ >= 0 && kind_ != Kind::Artist)
                    text(util::printf("%d songs", total_), hx + 98, hy + 42, XS, t.textFaint);
                // buttons (hit-testing happens in update via headerTapped)
                bool p0 = in && in->heldIn((int)hx + 96, (int)hy + 60, 90, 26);
                bool p1 = in && in->heldIn((int)hx + 190, (int)hy + 60, 80, 26);
                pill(hx + 96, hy + 61, 88, 24, p0 ? darken(t.accent, 0.85f) : t.accent);
                icon(ctxPlaying && a.player.st.isPlaying ? Icon::Pause : Icon::Play, hx + 112, hy + 73, 11, t.onAccent);
                text(ctxPlaying && a.player.st.isPlaying ? "Pause" : "Play", hx + 124, hy + 66, S, t.onAccent);
                pill(hx + 190, hy + 61, 80, 24, p1 ? t.surfaceHi : t.surface2);
                icon(Icon::Shuffle, hx + 205, hy + 73, 11, t.text);
                text("Shuffle", hx + 216, hy + 66, XS, t.text);
                circle(hx + 292, hy + 73, 12, filter_.empty() ? t.surface2 : t.accent);
                icon(Icon::Filter, hx + 292, hy + 73, 11, t.text);
            },
            [&](float fx, float fy) {
                if (loading_) spinner(fx + BOT_W / 2, fy + 15, 7, t.accent);
                else if (error_.kind == ErrKind::Forbidden) {
                    const auto& ln = wrap(describe(error_), textScale(XS), 290, 2);
                    for (size_t i = 0; i < ln.size(); i++) text(ln[i], fx + BOT_W / 2, fy + 2 + i * 12, XS, t.textDim, Center);
                } else if (error_.kind != ErrKind::None) text("Couldn't load. Tap to retry.", fx + BOT_W / 2, fy + 8, XS, t.danger, Center);
                else if (!filter_.empty()) text(util::printf("%d matches for \"%s\"", (int)rows_.size(), filter_.c_str()), fx + BOT_W / 2, fy + 8, XS, t.textFaint, Center);
            });
        if (error_.kind == ErrKind::Forbidden && rows_.empty()) list_.footerH = 40;

        if (header(name_, true, in, kindLabel())) { a.pop(); return; }
        if (ui::miniPlayer(in)) a.goPlayer();
    }

private:
    const char* kindLabel() const
    {
        switch (kind_) {
        case Kind::Playlist: return "PLAYLIST";
        case Kind::Album: return "ALBUM";
        case Kind::Liked: return "LIKED SONGS";
        default: return "ARTIST";
        }
    }

    void askFilter()
    {
        std::string f = filter_;
        if (keyboard("Find in " + name_, f, {}, "Find")) {
            filter_ = util::trim(f);
            dirty_ = true;
            list_.reset();
            if (!filter_.empty()) loadAll();   // search the whole collection, not just loaded pages
        }
    }

    void rebuild()
    {
        if (!dirty_) return;
        dirty_ = false;
        rows_.clear();
        auto match = [&](const Track& t) {
            return filter_.empty() || util::containsCI(t.name, filter_) || util::containsCI(t.artistLine(), filter_) ||
                   util::containsCI(t.albumName, filter_);
        };
        if (kind_ == Kind::Artist) {
            if (!tracks_.empty()) rows_.push_back({Row::Section, 0, "Popular"});
            for (size_t i = 0; i < tracks_.size(); i++)
                if (match(tracks_[i])) rows_.push_back({Row::TrackRow, (int)i, ""});
            if (!albums_.empty()) rows_.push_back({Row::Section, 0, "Discography"});
            for (size_t i = 0; i < albums_.size(); i++)
                if (filter_.empty() || util::containsCI(albums_[i].name, filter_)) rows_.push_back({Row::AlbumRow, (int)i, ""});
            return;
        }
        for (size_t i = 0; i < tracks_.size(); i++)
            if (match(tracks_[i])) rows_.push_back({Row::TrackRow, (int)i, ""});
    }

    // Fetch one page for the collection kind (worker thread).
    // Runs on a worker thread: uses only its arguments, never the screen.
    static bool fetchPage(Kind kind, const std::string& cid, int offset, std::vector<Track>& out, api::Page& pg,
                          ApiError& e, Album& albumMeta, std::vector<Album>& albumsOut, Artist& artistMeta)
    {
        switch (kind) {
        case Kind::Playlist: return api::playlistItems(cid, offset, out, pg, e);
        case Kind::Liked: return api::likedTracks(offset, out, pg, e, false);
        case Kind::Album:
            if (offset == 0) {
                if (!api::album(cid, albumMeta, out, e)) return false;
                pg.total = albumMeta.totalTracks;
                pg.nextOffset = (int)out.size() < albumMeta.totalTracks ? (int)out.size() : -1;
                return true;
            }
            return api::albumTracks(cid, offset, albumMeta, out, pg, e);
        case Kind::Artist: {
            if (offset == 0) {
                if (!api::artist(cid, artistMeta, e)) return false;
                ApiError e2;
                api::artistPopular(artistMeta, out, e2);
            }
            api::Page ap;
            bool ok = api::artistAlbums(cid, (int)albumsOut.size() + offset, albumsOut, ap, e);
            pg.total = -1;
            pg.nextOffset = -1;   // one page of discography keeps it light
            return ok || offset == 0;
        }
        }
        return false;
    }

    void loadFirst()
    {
        loading_ = true;
        int gen = ++gen_;
        Kind k = kind_;
        net::submit(net::Lane::Content, [this, alive = alive_, gen, k, cid = cid_] {
            std::vector<Track> tr;
            std::vector<Album> al;
            api::Page pg;
            ApiError e;
            Album meta;
            Artist artistMeta;
            bool ok = fetchPage(k, cid, 0, tr, pg, e, meta, al, artistMeta);
            net::postToMain([this, alive, gen, ok, tr, al, pg, e, meta, artistMeta, k] {
                if (!*alive) return;
                if (gen != gen_) return;
                loading_ = false;
                if (!ok) { error_ = e; dirty_ = true; return; }
                tracks_ = tr;
                albums_ = al;
                page_ = pg;
                total_ = k == Kind::Artist ? -1 : pg.total;
                if (k == Kind::Album) {
                    name_ = meta.name;
                    images_ = meta.images;
                    uri_ = meta.uri;
                    sub_ = meta.artistLine() + (meta.year().empty() ? "" : "  \xC2\xB7  " + meta.year());
                    albumMeta_ = meta;
                }
                if (k == Kind::Artist) {
                    name_ = artistMeta.name;
                    images_ = artistMeta.images;
                    uri_ = artistMeta.uri;
                    std::vector<std::string> g(artistMeta.genres.begin(),
                                               artistMeta.genres.begin() + std::min<size_t>(2, artistMeta.genres.size()));
                    sub_ = g.empty() ? "Artist" : util::joinNames(g);
                }
                dirty_ = true;
            });
        }, "coll");
    }

    void loadMore()
    {
        if (loading_ || page_.nextOffset < 0 || kind_ == Kind::Artist) return;
        loading_ = true;
        int gen = gen_, offset = page_.nextOffset;
        Album meta = albumMeta_;
        net::submit(net::Lane::Content, [this, alive = alive_, gen, offset, meta, k = kind_, cid = cid_] {
            std::vector<Track> tr;
            std::vector<Album> al;
            api::Page pg;
            ApiError e;
            Album m = meta;
            Artist am;
            bool ok = fetchPage(k, cid, offset, tr, pg, e, m, al, am);
            net::postToMain([this, alive, gen, ok, tr, pg, e] {
                if (!*alive) return;
                if (gen != gen_) return;
                loading_ = false;
                if (!ok) { error_ = e; return; }
                tracks_.insert(tracks_.end(), tr.begin(), tr.end());
                page_ = pg;
                dirty_ = true;
            });
        }, "coll-more");
    }

    void loadAll()
    {
        // Pull remaining pages (bounded) so the filter covers the whole collection.
        if (page_.nextOffset < 0 || loading_ || kind_ == Kind::Artist) return;
        loading_ = true;
        int gen = gen_, offset = page_.nextOffset;
        Album meta = albumMeta_;
        net::submit(net::Lane::Content, [this, alive = alive_, gen, offset, meta, k = kind_, cid = cid_] {
            int off = offset;
            for (int pages = 0; off >= 0 && pages < 40; pages++) {
                std::vector<Track> tr;
                std::vector<Album> al;
                api::Page pg;
                ApiError e;
                Album m = meta;
                Artist am;
                bool ok = fetchPage(k, cid, off, tr, pg, e, m, al, am);
                bool last = !ok || pg.nextOffset < 0 || pages == 39;
                net::postToMain([this, alive, gen, ok, tr, pg, e, last] {
                    if (!*alive) return;
                    if (gen != gen_) return;
                    if (!ok) error_ = e;
                    else { tracks_.insert(tracks_.end(), tr.begin(), tr.end()); page_ = pg; }
                    if (last) loading_ = false;
                    dirty_ = true;
                });
                if (!ok) break;
                off = pg.nextOffset;
            }
        }, "coll-more");
    }

    std::vector<std::string> trackUris() const
    {
        std::vector<std::string> v;
        for (auto& t : tracks_)
            if (!t.isLocal && !t.uri.empty()) v.push_back(t.uri);
        return v;
    }

    std::string contextUri() const
    {
        if (kind_ == Kind::Liked) {
            App& a = App::get();
            return a.userLoaded ? "spotify:user:" + a.user.id + ":collection" : "";
        }
        return uri_;
    }

    void playAll(bool shuffle)
    {
        App& a = App::get();
        std::string ctx = contextUri();
        if (!shuffle && !ctx.empty() && a.player.st.contextUri == ctx && a.player.st.isPlaying) {
            a.player.togglePlay();
            return;
        }
        if (shuffle && !a.player.st.shuffle) a.player.toggleShuffle();
        if (kind_ == Kind::Artist && !ctx.empty()) a.player.playContext(ctx);
        else if (!ctx.empty()) a.player.playContext(ctx);
        else a.player.playTracks(trackUris(), 0);
    }

    void activate(const Row& r, bool playNow)
    {
        App& a = App::get();
        if (r.type == Row::Section) return;
        if (r.type == Row::AlbumRow) {
            if (playNow) a.player.playContext(albums_[r.index].uri);
            else a.push(makeAlbum(albums_[r.index]));
            return;
        }
        const Track& t = tracks_[r.index];
        std::string ctx = kind_ == Kind::Artist ? "" : contextUri();
        if (playNow) {
            if (!ctx.empty()) a.player.playContext(ctx, t.uri, r.index);
            else {
                auto uris = trackUris();
                int idx = 0;
                for (size_t i = 0; i < uris.size(); i++)
                    if (uris[i] == t.uri) idx = (int)i;
                a.player.playTracks(uris, idx);
            }
            return;
        }
        a.openOverlay(makeTrackActions(t, ctx, r.index, ctx.empty() ? trackUris() : std::vector<std::string>{}));
    }

    Kind kind_;
    std::string cid_, name_, uri_;
    Images images_;
    std::string sub_, description_;
    Album albumMeta_;
    input::State* in_ = nullptr;
    ListView list_;
    std::vector<Track> tracks_;
    std::vector<Album> albums_;
    std::vector<Row> rows_;
    api::Page page_;
    int total_ = -1;
    bool loading_ = false;
    ApiError error_;
    int gen_ = 0;
    std::string filter_;
    bool dirty_ = true;
};

} // namespace

std::unique_ptr<Screen> makeLibrary() { return std::unique_ptr<Screen>(new LibraryScreen()); }

std::unique_ptr<Screen> makePlaylist(const Playlist& p)
{
    return std::unique_ptr<Screen>(new CollectionScreen(Kind::Playlist, p.id, p.name, p.uri, p.images,
                                                        p.ownerName.empty() ? "Playlist" : "by " + p.ownerName));
}

std::unique_ptr<Screen> makeAlbum(const Album& a)
{
    return std::unique_ptr<Screen>(new CollectionScreen(Kind::Album, a.id, a.name, a.uri, a.images, a.artistLine()));
}

std::unique_ptr<Screen> makeAlbumById(const std::string& id, const std::string& name)
{
    return std::unique_ptr<Screen>(new CollectionScreen(Kind::Album, id, name, "spotify:album:" + id, Images(), ""));
}

std::unique_ptr<Screen> makeArtist(const Artist& a)
{
    return std::unique_ptr<Screen>(new CollectionScreen(Kind::Artist, a.id, a.name, a.uri, a.images, "Artist"));
}

std::unique_ptr<Screen> makeArtistById(const std::string& id, const std::string& name)
{
    return std::unique_ptr<Screen>(new CollectionScreen(Kind::Artist, id, name, "spotify:artist:" + id, Images(), "Artist"));
}

std::unique_ptr<Screen> makeLikedSongs()
{
    return std::unique_ptr<Screen>(new CollectionScreen(Kind::Liked, "", "Liked Songs", "", Images(), "Your favourite songs"));
}

} // namespace app
