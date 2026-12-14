// STUDIO Games: the list of games on the card, the start checks (card, damaged game, memory) and the game screen.
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wformat-truncation"  // messages and names are cut to their buffers on purpose
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_app.h"
#include "game_builtin.h"
#include "game_pkg.h"
#include "game_port.h"
#include "game_rt.h"
#include "jx_core.h"
#include "jx_widgets.h"
#include "media_player.h"

namespace studio {
using namespace jx;
using namespace jx::ui;
using namespace studio::game;

namespace {

bool music_loaded() { return mplayer::player().has_track() || sound::playing(); }

// ---- a full-screen message (no card, no games) ------------------------------------------------------------------
class MessageScreen : public Screen {
public:
    MessageScreen(const char *title, const char *head, const char *body)
    {
        snprintf(title_, sizeof title_, "%s", title);
        snprintf(head_, sizeof head_, "%s", head);
        snprintf(body_, sizeof body_, "%s", body);
    }
    const char *title() const override { return title_; }
    bool key(const KeyEvent &e) override
    {
        Nav n = nav_of(e);
        if (n == Nav::Back || n == Nav::Ok) {
            ui::pop();
            return true;
        }
        return false;
    }
    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        c.text(*th.f_bold, a.x + a.w / 2, a.y + 10, head_, th.accent, Align::Center);
        c.textBox(*th.f_body, Rect{(int16_t)(a.x + 12), (int16_t)(a.y + 36), (int16_t)(a.w - 24), (int16_t)(a.h - 40)},
                  body_, th.text_dim, Align::Center);
    }

private:
    char title_[24], head_[40], body_[200];
};

// ---- the game itself --------------------------------------------------------------------------------------------
class GameScreen : public Screen {
public:
    explicit GameScreen(const Launch &l) : l_(l) {}
    ~GameScreen() override
    {
#if !defined(ESP_PLATFORM)
        if (phase_ == Phase::Running) sim_session_end();
#endif
    }
    bool fullscreen() const override { return true; }
    bool animating() const override { return phase_ == Phase::Waiting || phase_ == Phase::Running; }

    bool key(const KeyEvent &e) override
    {
        if (phase_ == Phase::Running) {
#if !defined(ESP_PLATFORM)
            sim_session_key(e);
#endif
            return true;
        }
        if (phase_ != Phase::Ended || !e.down()) return true;
        Nav n = nav_of(e);
        if (n == Nav::Back || n == Nav::Home) {
            ui::pop(Transition::Fade);
        } else if (n == Nav::Ok) {
            if (can_retry_) begin();
            else ui::pop(Transition::Fade);
        } else if ((e.base == 's' || e.base == 'S') && offer_stop_) {
            mplayer::player().stop();
            sound::stop();
            begin();
        }
        return true;
    }

    void update(uint32_t dt) override
    {
        wait_ms_ += dt;
        // start once this screen is fully on (the push transition and the "Loading" card are drawn)
        if (phase_ == Phase::Waiting && drawn_ && wait_ms_ >= 120) start();
#if !defined(ESP_PLATFORM)
        if (phase_ == Phase::Running) {
            Status st = sim_session_frame(dt);
            if (st != Status::Running) finish(sim_session_end());
        }
#endif
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        if (phase_ == Phase::Running) {
#if !defined(ESP_PLATFORM)
            sim_session_draw(c);
#endif
            return;
        }
        c.fillRect(a.x, a.y, a.w, a.h, hex(0x0B0E14));
        if (phase_ == Phase::Waiting) {
            c.text(*th.f_small, a.x + a.w / 2, a.y + 44, "Loading", th.text_dim, Align::Center);
            draw_marquee(c, *th.f_title, a.x + 8, a.y + 60, a.w - 16, l_.title, th.text, Align::Center);
            drawn_ = true;
            return;
        }
        // ended with an error
        c.text(*th.f_bold, a.x + 8, a.y + 4, head_, th.danger);
        c.textBox(*th.f_small, Rect{(int16_t)(a.x + 8), (int16_t)(a.y + 26), (int16_t)(a.w - 16), (int16_t)(a.h - 48)}, msg_,
                  th.text);
        KeyHint h[3];
        int n = 0;
        if (offer_stop_) h[n++] = {"S", "stop music"};
        h[n++] = can_retry_ ? KeyHint{"OK", "restart"} : KeyHint{"OK", "close"};
        h[n++] = {"ESC", "quit"};
        draw_key_hints(c, a, a.y + a.h - 18, h, n);
    }

private:
    enum class Phase : uint8_t { Waiting, Running, Ended };

    void begin()
    {
        phase_ = Phase::Waiting;
        drawn_ = false;
        wait_ms_ = 0;
        invalidate();
    }

    void start()
    {
#if defined(ESP_PLATFORM)
        SessionResult r = run_session(l_);   // blocks until the game ends; the framebuffer was its arena
        ui::request_redraw();
        finish(r);
#else
        phase_ = Phase::Running;
        if (!sim_session_start(l_)) finish(sim_session_end());
#endif
    }

    void finish(const SessionResult &r)
    {
        switch (r.status) {
            case Status::Restart: begin(); return;
            case Status::Quit:
            case Status::Interrupted:   // an alarm / the timer / a reminder: the shell rings it next
            case Status::Running:
                phase_ = Phase::Ended;
                ui::pop(Transition::None);
                return;
            default: break;
        }
        phase_ = Phase::Ended;
        can_retry_ = r.status == Status::Error;
        snprintf(head_, sizeof head_, "%s", r.status == Status::Error ? "Script error" : "Cannot start the game");
        snprintf(msg_, sizeof msg_, "%s", r.message);
        offer_stop_ = r.status == Status::LoadError && strstr(r.message, "memory") && music_loaded();
        if (offer_stop_) can_retry_ = true;
        invalidate();
    }

    Launch l_;
    Phase phase_ = Phase::Waiting;
    bool drawn_ = false, can_retry_ = false, offer_stop_ = false;
    uint32_t wait_ms_ = 0;
    char head_[32] = "", msg_[200] = "";
};

// ---- starting a game: checks, then the game screen ---------------------------------------------------------------
struct StartCtx {
    Launch l;
};

void start_checked(const Launch &l);

void on_stop_music(void *ctx, int choice)
{
    StartCtx *s = (StartCtx *)ctx;
    if (choice == 0) {
        mplayer::player().stop();
        sound::stop();
        start_checked(s->l);
    }
    delete s;
}

void start_checked(const Launch &l)
{
    Plan p;
    if (!preflight(l, port_heap_free(), p)) {
        if (strstr(p.why, "memory") && music_loaded()) {
            static const char *const kB[] = {"Stop", "Cancel"};
            StartCtx *s = new StartCtx{l};
            ui::push(new DialogScreen("Stop the music?", "The game needs the memory the music player is using.", kB, 2,
                                      on_stop_music, s, 0),
                     Transition::None);
            return;
        }
        static const char *const kOk[] = {"OK"};
        ui::push(new DialogScreen(strstr(p.why, "memory") ? "Not enough memory" : "Cannot start", p.why, kOk, 1, nullptr,
                                  nullptr, 0),
                 Transition::None);
        return;
    }
    ui::push(new GameScreen(l), Transition::Fade);
}

// ---- the list -----------------------------------------------------------------------------------------------------
class GamesList : public ListScreen {
public:
    GamesList(GameEntry *g, int n) : ListScreen("Games", n), g_(g), n_(n)
    {
        for (int i = 0; i < n; ++i) add(g[i].name, ItemKind::Action, IconId::Games, g[i].broken ? "damaged" : g[i].author);
        set_callbacks(this, on_select);
    }
    ~GamesList() override { free(g_); }

private:
    static void on_select(void *ctx, int i)
    {
        GamesList *s = (GamesList *)ctx;
        if (i < 0 || i >= s->n_) return;
        Launch l;
        char why[120];
        if (!make_launch(s->g_[i].folder, l, why, sizeof why)) {
            static const char *const kOk[] = {"OK"};
            char msg[200];
            snprintf(msg, sizeof msg, "%s\nCopy the game folder to the card again.", why);
            ui::push(new DialogScreen("Damaged game", msg, kOk, 1, nullptr, nullptr, 0), Transition::None);
            return;
        }
        start_checked(l);
    }
    GameEntry *g_;
    int n_;
};

}  // namespace

Screen *make_games()
{
    GameEntry *g = (GameEntry *)calloc(kMaxGames, sizeof(GameEntry));
    if (!g) return new MessageScreen("Games", "Not enough memory", "Close an app and try again.");
    int n = scan_games(g, kMaxGames);
    if (n < 0) {
        free(g);
        return new MessageScreen("Games", "No SD card", "Insert a microSD card with your games in /janus/games/.");
    }
    if (n == 0) {
        free(g);
        return new MessageScreen("Games", "No games yet",
                                 "Copy game folders to /janus/games/ on the card.");
    }
    GameEntry *fit = (GameEntry *)realloc(g, sizeof(GameEntry) * (size_t)n);   // the list stays while a game runs
    return new GamesList(fit ? fit : g, n);
}

Screen *make_3d()
{
    Launch l;
    snprintf(l.title, sizeof l.title, "3D demo");
    snprintf(l.scene, sizeof l.scene, "demo.j3d");
    snprintf(l.script, sizeof l.script, "demo.luac");
    l.scene_mem = game::kBuiltinScene;
    l.scene_len = sizeof game::kBuiltinScene;
    l.script_mem = game::kBuiltinCode;
    l.script_len = sizeof game::kBuiltinCode;
    Plan p;
    if (!preflight(l, port_heap_free(), p)) {
        if (strstr(p.why, "memory") && music_loaded()) {
            static const char *const kB[] = {"Stop", "Cancel"};
            StartCtx *s = new StartCtx{l};
            return new DialogScreen("Stop the music?", "The 3D demo needs the memory the music player is using.", kB, 2,
                                    on_stop_music, s, 0);
        }
        return new MessageScreen("3D", "Cannot start", p.why);
    }
    return new GameScreen(l);
}

void game_register_console()
{
    game::register_console();
}

}  // namespace studio
