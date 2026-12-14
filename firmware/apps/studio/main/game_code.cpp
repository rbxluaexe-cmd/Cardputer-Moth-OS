// STUDIO Code: runs a compiled Luau script from the card (/sd/janus/code/*.luac) and shows what it prints.
// The UI keeps running (no framebuffer borrowing): the script gets a smaller budget than a game. On the device the
// script runs on its own task (core 1) and ESC stops it; in the simulator it runs to the end inside update().
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wformat-truncation"  // messages and names are cut to their buffers on purpose
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <new>

#include "game_app.h"
#include "game_pkg.h"
#include "game_port.h"
#include "jx_assets.h"
#include "jx_core.h"
#include "jx_luau.h"
#include "jx_widgets.h"
#if defined(ESP_PLATFORM)
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

namespace studio {
using namespace jx;
using namespace jx::ui;
using namespace studio::game;

namespace {

constexpr size_t kCodeReserve = 24 * 1024;   // the UI keeps running: leave it more room than a game does
constexpr size_t kCodeMinBudget = 34 * 1024, kCodeMaxBudget = 56 * 1024;
constexpr int kLines = 40, kCols = 48;

class RunScreen : public Screen {
public:
    explicit RunScreen(const char *path, const char *name)
    {
        snprintf(path_, sizeof path_, "%s", path);
        snprintf(name_, sizeof name_, "%s", name);
        int cw = Canvas::textWidth(fonts::mono_11, "M");   // monospace: wrap where the screen ends
        wrap_ = cw > 0 ? (232 / cw < kCols - 1 ? 232 / cw : kCols - 1) : kCols - 1;
    }
    ~RunScreen() override
    {
        // G0 pops to the home screen whatever runs: stop the script and wait for its task (it checks every 10 ms)
        vm_stop_.store(true);
#if defined(ESP_PLATFORM)
        while (running_.load()) vTaskDelay(pdMS_TO_TICKS(5));
#endif
    }
    const char *title() const override { return name_; }
    bool animating() const override { return running_.load() || changed_.load(); }
    void enter() override
    {
        if (!started_) start();
    }

    bool key(const KeyEvent &e) override
    {
        if (!e.down()) return true;
        Nav n = nav_rep(e);
        if (running_.load()) {
            if (n == Nav::Back || n == Nav::Home) vm_stop_.store(true);
            return true;
        }
        if (n == Nav::Back || n == Nav::Home) ui::pop();
        else if (n == Nav::Ok) start();
        else if (n == Nav::Up && scroll_ < nlines_) ++scroll_, invalidate();
        else if (n == Nav::Down && scroll_ > 0) --scroll_, invalidate();
        return true;
    }

    void update(uint32_t) override
    {
#if !defined(ESP_PLATFORM)
        if (running_.load()) run();   // the simulator: synchronous
#endif
        if (changed_.exchange(false)) invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const Font &f = fonts::mono_11;
        const int lh = 14, top = a.y + 2, rows = (a.h - 20) / lh;
        c.fillRect(a.x, a.y, a.w, a.h - 18, hex(0x0B0E14));
        int last = nlines_ - scroll_;   // exclusive
        int first = last - rows;
        if (first < 0) first = 0;
        for (int i = first, y = top; i < last; ++i, y += lh)
            c.textClip(f, a.x + 4, y - 2, a.w - 8, lines_[i % kLines], hex(0xD8E0EA));
        char st[96];
        Color col = th.text_dim;
        if (running_.load()) snprintf(st, sizeof st, "running...   ESC stop");
        else if (!ok_) {
            snprintf(st, sizeof st, "%s", status_);
            col = th.danger;
        } else snprintf(st, sizeof st, "%s   OK again  ESC close", status_);
        c.fillRect(a.x, a.y + a.h - 18, a.w, 18, th.surface);
        draw_marquee(c, *th.f_small, a.x + 4, a.y + a.h - 17, a.w - 8, st, col);
    }

private:
    void start()
    {
        started_ = true;
        nlines_ = 0;
        scroll_ = 0;
        cur_col_ = 0;
        ok_ = true;
        status_[0] = 0;
        vm_stop_.store(false);
        running_.store(true);
        changed_.store(true);
#if defined(ESP_PLATFORM)
        if (xTaskCreatePinnedToCore(task, "code", 10240, this, 2, nullptr, 1) != pdPASS) {
            snprintf(status_, sizeof status_, "cannot start the script task (memory)");
            ok_ = false;
            running_.store(false);
        }
#endif
    }

#if defined(ESP_PLATFORM)
    static void task(void *p)
    {
        ((RunScreen *)p)->run();
        vTaskDelete(nullptr);
    }
#endif

    static void on_print(void *ud, const char *s, size_t n)
    {
        RunScreen *r = (RunScreen *)ud;
        r->append(s, n);
        r->append("\n", 1);
    }
    static bool on_poll(void *ud)
    {
        RunScreen *r = (RunScreen *)ud;
#if defined(ESP_PLATFORM)
        if (++r->polls_ % 5 == 0) vTaskDelay(1);   // a busy script must not starve the idle task (watchdog)
#endif
        return r->vm_stop_.load();
    }

    void append(const char *s, size_t n)
    {
        for (size_t i = 0; i < n; ++i) {
            if (nlines_ == 0) {
                nlines_ = 1;
                lines_[0][0] = 0;
            }
            char *line = lines_[(nlines_ - 1) % kLines];
            if (s[i] == '\n' || cur_col_ >= wrap_) {
                nlines_++;
                lines_[(nlines_ - 1) % kLines][0] = 0;
                cur_col_ = 0;
                if (s[i] == '\n') continue;
                line = lines_[(nlines_ - 1) % kLines];
            }
            line[cur_col_++] = s[i] == '\t' ? ' ' : s[i];
            line[cur_col_] = 0;
        }
        changed_.store(true);
    }

    // The file through jx::storage (the card on the device, the simulated card on the PC), then Vm::load_buffer
    jx::luau::Result run_file(jx::luau::Vm &vm)
    {
        jx::luau::Result r;
        r.status = jx::luau::Result::FileError;
        long n = storage::file_size(path_);
        if (n <= 0 || n > 96 * 1024) {
            snprintf(r.message, sizeof r.message, "cannot read %s", name_);
            return r;
        }
        char *buf = (char *)malloc((size_t)n);
        if (!buf) {
            snprintf(r.message, sizeof r.message, "not enough memory to read %s (%ld bytes)", name_, n);
            return r;
        }
        long got = storage::read_all(path_, buf, (size_t)n);
        char chunk[48];
        snprintf(chunk, sizeof chunk, "=%s", name_);
        size_t cl = strlen(chunk);
        if (cl > 5 && !strcmp(chunk + cl - 5, ".luac")) chunk[cl - 1] = 'u';   // errors read "name.luau:3: ..."
        if (got == n) r = vm.load_buffer(chunk, buf, (size_t)n);
        else snprintf(r.message, sizeof r.message, "cannot read %s", name_);
        free(buf);
        return r;
    }

    void run()
    {
        size_t fr = port_heap_free();
        size_t avail = fr > kCodeReserve ? fr - kCodeReserve : 0;
        size_t budget = avail / 16 * 13;
        if (budget > kCodeMaxBudget) budget = kCodeMaxBudget;
        if (budget < kCodeMinBudget) {
            snprintf(status_, sizeof status_, "not enough memory (%u KB free)", (unsigned)(fr / 1024));
            ok_ = false;
        } else {
            jx::luau::Vm *vm = new (std::nothrow) jx::luau::Vm();
            jx::luau::Config cfg;
            cfg.budget = budget;
            cfg.libs = jx::luau::LIB_GAME | jx::luau::LIB_OS | jx::luau::LIB_UTF8 | jx::luau::LIB_BUFFER;
            cfg.print = on_print;
            cfg.print_ud = this;
            cfg.poll = on_poll;
            cfg.poll_ud = this;
            if (!vm || !vm->open(cfg)) {
                snprintf(status_, sizeof status_, "Luau: %s", vm ? vm->last().message : "out of memory");
                ok_ = false;
            } else {
#if !defined(ESP_PLATFORM)
                vm->limits.time_ms = 2000;   // simulator: nobody presses ESC during a test script
#endif
                jx::luau::Result r = run_file(*vm);
                jx::luau::Mem m = vm->mem();
                ok_ = r.ok();
                if (ok_)
                    snprintf(status_, sizeof status_, "done %lu ms, %u KB", (unsigned long)(r.us / 1000),
                             (unsigned)((m.peak + 1023) / 1024));
                else if (r.status == jx::luau::Result::Stopped)
                    snprintf(status_, sizeof status_, "stopped");
                else
                    snprintf(status_, sizeof status_, "%s", r.message);
            }
            delete vm;
        }
        changed_.store(true);
        running_.store(false);
    }

    char path_[128], name_[40];
    char lines_[kLines][kCols];
    int nlines_ = 0, scroll_ = 0, cur_col_ = 0, wrap_ = kCols - 1;
    uint32_t polls_ = 0;
    bool started_ = false, ok_ = true;
    char status_[160] = "";
    std::atomic<bool> running_{false}, changed_{false}, vm_stop_{false};
};

struct CodeList {
    char names[24][40];
    int n;
};

bool code_cb(void *ctx, const char *name, bool is_dir, long, time_t)
{
    CodeList *l = (CodeList *)ctx;
    size_t len = strlen(name);
    if (is_dir || len < 6 || len >= sizeof l->names[0] || strcmp(name + len - 5, ".luac")) return true;
    if (l->n >= 24) return false;
    snprintf(l->names[l->n++], sizeof l->names[0], "%s", name);
    return true;
}

class CodeScreen : public ListScreen {
public:
    explicit CodeScreen(CodeList *l) : ListScreen("Code", l->n), l_(l)
    {
        for (int i = 0; i < l->n; ++i) add(l->names[i], ItemKind::Action, IconId::Code);
        set_callbacks(this, on_select);
    }
    ~CodeScreen() override { free(l_); }

private:
    static void on_select(void *ctx, int i)
    {
        CodeScreen *s = (CodeScreen *)ctx;
        char path[128];
        snprintf(path, sizeof path, "%s/%s", kCodeDir, s->l_->names[i]);
        ui::push(new RunScreen(path, s->l_->names[i]));
    }
    CodeList *l_;
};

class Note : public Screen {
public:
    Note(const char *head, const char *body) : head_(head), body_(body) {}
    const char *title() const override { return "Code"; }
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
    const char *head_, *body_;
};

}  // namespace

Screen *make_code()
{
    if (!storage::sd_ok()) return new Note("No SD card", "Insert a microSD card with scripts in /janus/code/.");
    CodeList *l = (CodeList *)calloc(1, sizeof(CodeList));
    if (!l) return new Note("Not enough memory", "Close an app and try again.");
    storage::list_dir(kCodeDir, code_cb, l);
    if (l->n == 0) {
        free(l);
        return new Note("No scripts yet", "Compile with tools/luau/bin/luau-compile --binary and copy the .luac files to "
                                          "/janus/code/ on the card.");
    }
    // sorted by name
    for (int i = 1; i < l->n; ++i)
        for (int k = i; k > 0 && strcmp(l->names[k - 1], l->names[k]) > 0; --k) {
            char t[40];
            memcpy(t, l->names[k], sizeof t);
            memcpy(l->names[k], l->names[k - 1], sizeof t);
            memcpy(l->names[k - 1], t, sizeof t);
        }
    return new CodeScreen(l);
}

}  // namespace studio
