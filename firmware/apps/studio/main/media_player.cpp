// STUDIO Media: directory pool + the player (queue, shuffle, repeat, auto-advance, errors, resume point).
#include "media_player.h"
#include <algorithm>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <new>

namespace studio::mplayer {
using namespace jx;

namespace {

constexpr uint32_t kGraceMs = 900;        // after music_play(): ignore a stale Idle/Ended/Error
constexpr uint32_t kErrShowMs = 2000;     // "Cannot play this file"
constexpr uint32_t kSaveEveryMs = 5000;   // resume point while playing
constexpr uint32_t kPausedHoldMs = 5u * 60u * 1000u;
constexpr int kMaxErrors = 3;

// Case-insensitive "natural" order: digit runs compare by value, so "Track 2" comes before "Track 10".
int nat_cmp(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (isdigit(ca) && isdigit(cb)) {
            const char *ea = a, *eb = b;
            while (*a == '0' && isdigit((unsigned char)a[1])) a++;
            while (*b == '0' && isdigit((unsigned char)b[1])) b++;
            const char *sa = a, *sb = b;
            while (isdigit((unsigned char)*ea)) ea++;
            while (isdigit((unsigned char)*eb)) eb++;
            ptrdiff_t la = ea - sa, lb = eb - sb;
            if (la != lb) return la < lb ? -1 : 1;
            int c = strncmp(sa, sb, (size_t)la);
            if (c) return c < 0 ? -1 : 1;
            a = ea;
            b = eb;
            continue;
        }
        int la = ca < 128 ? tolower(ca) : ca, lb = cb < 128 ? tolower(cb) : cb;
        if (la != lb) return la < lb ? -1 : 1;
        a++;
        b++;
    }
    if (*a) return 1;
    if (*b) return -1;
    return 0;
}

bool ci_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    return !*a && !*b;
}

struct ScanCtx {
    Dir *d;
    size_t used, cap;
};

bool scan_cb(void *c, const char *name, bool is_dir, long, time_t)
{
    ScanCtx *s = (ScanCtx *)c;
    Dir *d = s->d;
    if (name[0] == '.') return true;
    size_t len = strlen(name);
    if (len > 255) return true;
    if (is_dir) {
        if (ci_eq(name, "System Volume Information") || ci_eq(name, "$RECYCLE.BIN")) return true;
    } else if (!media::is_audio(name)) return true;
    if (d->n >= kMaxEntries || s->used + len + 2 > s->cap) {
        d->truncated = true;
        return false;  // stop reading the folder
    }
    d->off[d->n++] = (uint16_t)s->used;
    d->pool[s->used++] = is_dir ? 1 : 0;
    memcpy(d->pool + s->used, name, len + 1);
    s->used += len + 1;
    if (is_dir) d->nfolders++;
    return true;
}

}  // namespace

// ============================================================================================ Dir
Dir::~Dir()
{
    free(pool);
    free(off);
}

int Dir::find(const char *nm) const
{
    for (int i = 0; i < n; i++)
        if (!strcmp(name(i), nm)) return i;
    return -1;
}

std::shared_ptr<Dir> Dir::scan(const char *path)
{
    std::shared_ptr<Dir> d(new (std::nothrow) Dir());
    if (!d) return nullptr;
    snprintf(d->path, sizeof d->path, "%s", path);
    size_t cap = 24576;
    while (cap >= 4096 && !d->pool) {
        d->pool = (char *)malloc(cap);
        if (!d->pool) cap /= 2;
    }
    d->off = (uint16_t *)malloc(sizeof(uint16_t) * kMaxEntries);
    if (!d->pool || !d->off) return d;  // ok stays false
    ScanCtx sc{d.get(), 0, cap};
    int r = storage::list_dir(path, scan_cb, &sc);
    if (r < 0) return d;
    d->ok = true;
    const char *pool = d->pool;
    std::sort(d->off, d->off + d->n, [pool](uint16_t a, uint16_t b) {
        bool da = pool[a] == 1, db = pool[b] == 1;
        if (da != db) return da;
        int c = nat_cmp(pool + a + 1, pool + b + 1);
        if (c) return c < 0;
        return strcmp(pool + a + 1, pool + b + 1) < 0;
    });
    // give the unused part of the pool back
    if (sc.used && sc.used < cap) {
        char *p = (char *)realloc(d->pool, sc.used);
        if (p) d->pool = p;
    }
    if (d->n && d->n < kMaxEntries) {
        uint16_t *o = (uint16_t *)realloc(d->off, sizeof(uint16_t) * (size_t)d->n);
        if (o) d->off = o;
    }
    return d;
}

// ============================================================================================ helpers
void fmt_time(char *out, size_t cap, uint32_t ms)
{
    uint32_t s = ms / 1000;
    if (s >= 3600) snprintf(out, cap, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    else snprintf(out, cap, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

void strip_ext(const char *name, char *out, size_t cap)
{
    snprintf(out, cap, "%s", name);
    char *dot = strrchr(out, '.');
    if (dot && dot != out && strlen(dot) == 4) *dot = 0;
}

// ============================================================================================ Player
Player &player()
{
    static Player p;
    return p;
}

Player::Player()
{
    vol_ = settings::get_i("m_vol", 60);
    if (vol_ < 0) vol_ = 0;
    if (vol_ > 100) vol_ = 100;
    shuffle_ = settings::get_i("m_shuf", 0) != 0;
    int r = settings::get_i("m_rep", 0);
    rep_ = r == 1 ? Repeat::All : r == 2 ? Repeat::One : Repeat::Off;
    info_.state = sound::Music::Idle;
    load_resume();
}

void Player::load_resume()
{
    char dir[kPathCap + 64], trk[260];
    settings::get_s("m_dir", dir, sizeof dir, "");
    settings::get_s("m_trk", trk, sizeof trk, "");
    rs_valid_ = dir[0] && trk[0];
    if (!rs_valid_) return;
    settings::get_s("m_ttl", rs_title_, sizeof rs_title_, "");
    if (!rs_title_[0]) strip_ext(trk, rs_title_, sizeof rs_title_);
    int32_t p = settings::get_i("m_pos", 0);
    rs_pos_ = p < 0 ? 0 : (uint32_t)p;
}

uint32_t Player::rnd()
{
    seed_ ^= seed_ << 13;
    seed_ ^= seed_ >> 17;
    seed_ ^= seed_ << 5;
    return seed_;
}

Disp Player::disp() const
{
    switch (ph_) {
        case Ph::None: return Disp::None;
        case Ph::ErrShow: return Disp::Error;
        case Ph::Stopped: return finished_ ? Disp::Finished : Disp::Stopped;
        case Ph::Active: break;
    }
    switch (info_.state) {
        case sound::Music::Playing: return Disp::Playing;
        case sound::Music::Paused: return Disp::Paused;
        case sound::Music::Error: return Disp::Error;
        default: return Disp::Loading;
    }
}

void Player::set_hold(bool on)
{
    if (on == held_) return;
    held_ = on;
    if (on) power::hold("music");
    else power::release("music");
}

// ---------------------------------------------------------------------------------- queue
void Player::build_order(int first_entry)
{
    free(order_);
    order_ = nullptr;
    nq_ = dir_ ? dir_->nfiles() : 0;
    if (nq_ <= 0) { nq_ = 0; qpos_ = 0; return; }
    order_ = (uint16_t *)malloc(sizeof(uint16_t) * (size_t)nq_);
    if (!order_) { nq_ = 0; qpos_ = 0; return; }
    for (int k = 0; k < nq_; k++) order_[k] = (uint16_t)(dir_->nfolders + k);
    qpos_ = first_entry - dir_->nfolders;
    if (qpos_ < 0 || qpos_ >= nq_) qpos_ = 0;
    if (shuffle_) {
        for (int i = nq_ - 1; i > 0; i--) std::swap(order_[i], order_[rnd() % (uint32_t)(i + 1)]);
        for (int k = 0; k < nq_; k++)
            if (order_[k] == first_entry) { std::swap(order_[0], order_[k]); break; }
        qpos_ = 0;
    }
}

void Player::reshuffle(int avoid_entry)
{
    if (!order_ || nq_ < 2) return;
    for (int i = nq_ - 1; i > 0; i--) std::swap(order_[i], order_[rnd() % (uint32_t)(i + 1)]);
    if (order_[0] == avoid_entry) std::swap(order_[0], order_[1 + rnd() % (uint32_t)(nq_ - 1)]);
}

void Player::play_entry(const std::shared_ptr<Dir> &d, int entry, uint32_t start_ms)
{
    if (!d || entry < 0 || entry >= d->n || d->is_dir(entry)) return;
    dir_ = d;
    cur_ = entry;
    errors_ = 0;
    build_order(entry);
    start_track(start_ms);
}

void Player::go_queue(int qpos, uint32_t start_ms)
{
    if (!order_ || qpos < 0 || qpos >= nq_) return;
    qpos_ = qpos;
    cur_ = order_[qpos];
    start_track(start_ms);
}

void Player::start_track(uint32_t start_ms)
{
    ph_ = Ph::Active;
    finished_ = false;
    gave_up_ = false;
    last_pos_ = start_ms;
    paused_ms_ = 0;
    save_ms_ = 0;
    if (!dir_ || cur_ < 0 || cur_ >= dir_->n) { ph_ = Ph::ErrShow; err_ms_ = 0; return; }
    const char *nm = dir_->name(cur_);
    int w = snprintf(path_, sizeof path_, "%s/%s", dir_->path, nm);
    media::Tags t;
    title_[0] = artist_[0] = album_[0] = 0;
    bool fits = w > 0 && (size_t)w < sizeof path_;
    if (fits && media::read_tags(path_, &t)) {
        snprintf(title_, sizeof title_, "%s", t.title);
        snprintf(artist_, sizeof artist_, "%s", t.artist);
        snprintf(album_, sizeof album_, "%s", t.album);
    }
    if (!title_[0]) strip_ext(nm, title_, sizeof title_);
    memset(&info_, 0, sizeof info_);
    info_.state = sound::Music::Loading;
    info_.pos_ms = start_ms;
    bool ok = fits && sound::music_play(path_, start_ms, (uint8_t)(vol_ < 1 ? 1 : vol_));
    if (!ok) {
        ph_ = Ph::ErrShow;
        err_ms_ = 0;
        set_hold(false);
        return;
    }
    grace_ = kGraceMs;
    set_hold(true);
    save();
}

bool Player::advance(bool autoplay)
{
    if (nq_ <= 0 || !order_) return false;
    int np = qpos_ + 1;
    if (np >= nq_) {
        if (autoplay && rep_ != Repeat::All) return false;
        if (shuffle_) reshuffle(order_[nq_ - 1]);
        np = 0;
    }
    go_queue(np, 0);
    return true;
}

void Player::finish()
{
    ph_ = Ph::Stopped;
    finished_ = true;
    last_pos_ = 0;
    resume_ms_ = 0;
    info_.pos_ms = 0;
    set_hold(false);
    save();
}

void Player::on_ended()
{
    if (rep_ == Repeat::One) { start_track(0); return; }
    if (!advance(true)) finish();
}

// ---------------------------------------------------------------------------------- commands
void Player::toggle()
{
    switch (disp()) {
        case Disp::Playing:
            sound::music_pause(true);
            info_.state = sound::Music::Paused;
            paused_ms_ = 0;
            last_pos_ = info_.pos_ms;
            save_pos();
            break;
        case Disp::Paused:
            sound::music_pause(false);
            info_.state = sound::Music::Playing;
            paused_ms_ = 0;
            set_hold(true);
            break;
        case Disp::Stopped: start_track(resume_ms_); break;
        case Disp::Finished:
        case Disp::Error:
            errors_ = 0;
            start_track(0);
            break;
        default: break;
    }
}

void Player::seek_rel(int32_t delta)
{
    Disp d = disp();
    if (d == Disp::Stopped || d == Disp::Finished) {
        int64_t t = (int64_t)(d == Disp::Stopped ? resume_ms_ : 0) + delta;
        if (t < 0) t = 0;
        start_track((uint32_t)t);
        return;
    }
    if (d != Disp::Playing && d != Disp::Paused) return;
    int64_t t = (int64_t)info_.pos_ms + delta;
    if (t < 0) t = 0;
    if (info_.len_ms > 1000 && t > (int64_t)info_.len_ms - 500) t = (int64_t)info_.len_ms - 500;
    if (t < 0) t = 0;
    sound::music_seek((uint32_t)t);
    info_.pos_ms = (uint32_t)t;
    last_pos_ = (uint32_t)t;
}

void Player::next()
{
    if (ph_ == Ph::None) return;
    errors_ = 0;
    if (!advance(false)) { if (nq_ > 0) go_queue(0, 0); }
}

void Player::prev()
{
    if (ph_ == Ph::None) return;
    errors_ = 0;
    Disp d = disp();
    uint32_t pos = d == Disp::Stopped ? resume_ms_ : d == Disp::Finished ? 0 : info_.pos_ms;
    if (pos >= 3000 || nq_ <= 0) {
        if (d == Disp::Playing || d == Disp::Paused) { sound::music_seek(0); info_.pos_ms = 0; last_pos_ = 0; }
        else start_track(0);
        return;
    }
    int pp = qpos_ - 1;
    if (pp < 0) {
        if (rep_ == Repeat::All) pp = nq_ - 1;
        else {  // first track: restart it
            if (d == Disp::Playing || d == Disp::Paused) { sound::music_seek(0); info_.pos_ms = 0; last_pos_ = 0; }
            else start_track(0);
            return;
        }
    }
    go_queue(pp, 0);
}

void Player::volume_delta(int d)
{
    int v = vol_ + d;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (v == vol_) return;
    vol_ = v;
    sound::music_set_volume((uint8_t)(vol_ < 1 ? 1 : vol_));
    prefs_dirty_ = true;
    prefs_ms_ = 0;
}

void Player::toggle_shuffle()
{
    shuffle_ = !shuffle_;
    settings::set_i("m_shuf", shuffle_ ? 1 : 0);
    if (ph_ != Ph::None && dir_ && cur_ >= 0) build_order(cur_);
}

void Player::cycle_repeat()
{
    rep_ = rep_ == Repeat::Off ? Repeat::All : rep_ == Repeat::All ? Repeat::One : Repeat::Off;
    settings::set_i("m_rep", rep_ == Repeat::All ? 1 : rep_ == Repeat::One ? 2 : 0);
}

void Player::stop()
{
    if (ph_ != Ph::None) {
        save();
        sound::stop();
    }
    set_hold(false);
    ph_ = Ph::None;
    cur_ = -1;
    nq_ = 0;
    free(order_);
    order_ = nullptr;
    dir_.reset();
}

bool Player::resume_saved()
{
    if (!rs_valid_) return false;
    char dir[kPathCap + 64], trk[260];
    settings::get_s("m_dir", dir, sizeof dir, "");
    settings::get_s("m_trk", trk, sizeof trk, "");
    std::shared_ptr<Dir> d = Dir::scan(dir);
    int e = (d && d->ok) ? d->find(trk) : -1;
    if (e < 0 || d->is_dir(e)) {
        settings::set_s("m_trk", "");  // gone: stop offering it
        rs_valid_ = false;
        return false;
    }
    play_entry(d, e, rs_pos_);
    return true;
}

void Player::save()
{
    if (ph_ == Ph::None || !dir_ || cur_ < 0 || cur_ >= dir_->n) return;
    settings::set_s("m_dir", dir_->path);
    settings::set_s("m_trk", dir_->name(cur_));
    settings::set_s("m_ttl", title_);
    settings::set_i("m_pos", (int32_t)last_pos_);
    rs_valid_ = true;
    snprintf(rs_title_, sizeof rs_title_, "%s", title_);
    rs_pos_ = last_pos_;
}

void Player::release()
{
    set_hold(false);
    ph_ = Ph::None;
    cur_ = -1;
    nq_ = 0;
    free(order_);
    order_ = nullptr;
    dir_.reset();
}

void Player::save_pos()
{
    if (ph_ == Ph::None) return;
    settings::set_i("m_pos", (int32_t)last_pos_);
    rs_pos_ = last_pos_;
}

void Player::leave()
{
    if (prefs_dirty_) { settings::set_i("m_vol", vol_); prefs_dirty_ = false; }
    if (ph_ == Ph::None) return;
    save();
    Disp d = disp();
    if (d == Disp::Playing || d == Disp::Paused || d == Disp::Loading) return;  // still going: keep the queue
    release();
}

// ---------------------------------------------------------------------------------- per-frame
bool Player::tick(uint32_t dt)
{
    if (prefs_dirty_) {
        prefs_ms_ += dt;
        if (prefs_ms_ >= 800) { settings::set_i("m_vol", vol_); prefs_dirty_ = false; }
    }
    if (ph_ == Ph::None) return false;

    if (ph_ == Ph::ErrShow) {
        err_ms_ += dt;
        if (err_ms_ >= kErrShowMs) {
            if (++errors_ >= kMaxErrors) {
                sound::stop();
                ph_ = Ph::Stopped;
                finished_ = false;
                gave_up_ = true;
                resume_ms_ = 0;
                set_hold(false);
            } else if (!advance(true)) {
                finish();
            }
        }
    } else if (ph_ == Ph::Active) {
        if (grace_ > dt) grace_ -= dt;
        else grace_ = 0;
        sound::MusicInfo mi = sound::music_info();
        const bool mine = !strcmp(mi.path, path_);
        const bool live = mi.state == sound::Music::Playing || mi.state == sound::Music::Paused ||
                          mi.state == sound::Music::Loading;
        if (live && !mine) {
            // someone else (an alarm, a ringtone preview) took the voice
            if (grace_ == 0) { ph_ = Ph::Stopped; finished_ = false; resume_ms_ = last_pos_; set_hold(false); }
        } else if (grace_ > 0 && !live) {
            // stale state from the previous track: wait
        } else {
            const uint32_t keep_pos = info_.pos_ms, keep_len = info_.len_ms;
            info_ = mi;
            switch (mi.state) {
                case sound::Music::Loading:
                    info_.pos_ms = keep_pos;
                    break;
                case sound::Music::Playing:
                    errors_ = 0;
                    last_pos_ = mi.pos_ms;
                    paused_ms_ = 0;
                    set_hold(true);
                    save_ms_ += dt;
                    if (save_ms_ >= kSaveEveryMs) { save_ms_ = 0; save_pos(); }
                    break;
                case sound::Music::Paused:
                    last_pos_ = mi.pos_ms;
                    paused_ms_ += dt;
                    if (paused_ms_ >= kPausedHoldMs) set_hold(false);
                    break;
                case sound::Music::Ended:
                    on_ended();
                    break;
                case sound::Music::Error:
                    info_.pos_ms = 0;
                    info_.len_ms = keep_len;
                    ph_ = Ph::ErrShow;
                    err_ms_ = 0;
                    set_hold(false);
                    break;
                case sound::Music::Idle:
                    info_.pos_ms = last_pos_;  // keep showing where it stopped
                    info_.len_ms = keep_len;
                    ph_ = Ph::Stopped;  // replaced by an alarm / stopped elsewhere: ENTER resumes from here
                    finished_ = false;
                    resume_ms_ = last_pos_;
                    set_hold(false);
                    save_pos();
                    break;
            }
        }
    }

    if (ph_ == Ph::Stopped && ui_ <= 0) {  // finished while the app is closed: nothing left to show
        release();
        return true;
    }
    Disp d = disp();
    uint32_t pos_q = info_.pos_ms / 250;
    bool changed = d != shown_disp_ || cur_ != shown_cur_ || pos_q != shown_pos_;
    shown_disp_ = d;
    shown_cur_ = cur_;
    shown_pos_ = pos_q;
    return changed;
}

}  // namespace studio::mplayer

namespace studio::mplayer {
// Plays one file by full path (the Files app): the queue becomes the audio files of its folder.
bool play_file(const char *path)
{
    const char *sl = path ? strrchr(path, '/') : nullptr;
    if (!sl || sl == path || !sl[1]) return false;
    char folder[kPathCap + 64];
    const size_t fl = (size_t)(sl - path);
    if (fl >= sizeof folder) return false;
    memcpy(folder, path, fl);
    folder[fl] = 0;
    std::shared_ptr<Dir> d = Dir::scan(folder);
    if (!d || !d->ok) return false;
    const int e = d->find(sl + 1);
    if (e < 0 || d->is_dir(e)) return false;
    player().play_entry(d, e);
    return true;
}
}  // namespace studio::mplayer
