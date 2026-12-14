// Remote app: the menus. Home (My remotes, Find my TV, Pick a brand, Universal, From microSD), device types,
// brands (type a letter to jump), the remotes of a brand, and the .ir files on the card.
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"
#include "jx_lab.h"
#include "remote_app.h"
#include "remote_common.h"

namespace studio::remote {
using namespace jx;
using namespace jx::ui;
namespace irdb = jx::lab::irdb;

namespace {

// case-insensitive compare (strcasecmp is not on every PC compiler the simulator uses)
int icmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        const int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y || !x) return x - y;
    }
}

void open_source(Source *s, const char *err)
{
    if (s) push(make_pad(s));
    else toast(err);
}

// ---------------- remotes of one brand ----------------
class Sets : public ListScreen {
public:
    explicit Sets(int brand) : ListScreen(irdb::brand_name(brand), irdb::set_count(brand)), brand_(brand)
    {
        for (int i = 0; i < irdb::set_count(brand); i++) {
            const int s = irdb::set_index(brand, i);
            char v[12];
            snprintf(v, sizeof v, "%d keys", irdb::set_buttons(s));
            add(irdb::set_model(s), ItemKind::Submenu, IconId::Infrared, v);
        }
        set_callbacks(this, [](void *ctx, int i) {
            push(make_pad(source_db(irdb::set_index(((Sets *)ctx)->brand_, i))));
        });
    }

private:
    int brand_;
};

// ---------------- brands of one device type (a letter jumps to the first brand with it) ----------------
class Brands : public ListScreen {
public:
    explicit Brands(int cat) : ListScreen(irdb::cat_name(cat), irdb::brand_count(cat)), cat_(cat)
    {
        for (int i = 0; i < irdb::brand_count(cat); i++) {
            const int b = irdb::brand_index(cat, i);
            char v[12];
            snprintf(v, sizeof v, irdb::set_count(b) == 1 ? "1 remote" : "%d remotes", irdb::set_count(b));
            add(irdb::brand_name(b), ItemKind::Submenu, IconId::None, v);
        }
        set_callbacks(this, [](void *ctx, int i) {
            const int b = irdb::brand_index(((Brands *)ctx)->cat_, i);
            if (irdb::set_count(b) == 1) push(make_pad(source_db(irdb::set_index(b, 0))));
            else push(new Sets(b));
        });
    }
    bool key(const KeyEvent &e) override
    {
        const char ch = (char)tolower((unsigned char)e.ch);
        if ((e.flags & KF_DOWN) && ch && isalnum((unsigned char)ch) && !(e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN))) {
            const int n = irdb::brand_count(cat_);
            // next brand starting with this letter after the current one (pressing it again walks through them)
            for (int k = 1; k <= n; k++) {
                const int i = (selected() + k) % n;
                if (tolower((unsigned char)irdb::brand_name(irdb::brand_index(cat_, i))[0]) == ch) {
                    set_selected(i, true);
                    return true;
                }
            }
            return true;
        }
        return ListScreen::key(e);
    }

private:
    int cat_;
};

// ---------------- device types ----------------
class Cats : public ListScreen {
public:
    Cats() : ListScreen("Pick a brand", irdb::cat_count())
    {
        for (int c = 0; c < irdb::cat_count(); c++) {
            char v[16];
            snprintf(v, sizeof v, "%d brands", irdb::brand_count(c));
            add(irdb::cat_name(c), ItemKind::Submenu, IconId::Infrared, v);
        }
        set_callbacks(this, [](void *, int i) { push(make_brands(i)); });
    }
};

// ---------------- .ir files on the card (read only) ----------------
class Card : public ListScreen {
public:
    explicit Card(const char *dir) : ListScreen("microSD remotes", kMax + 1)
    {
        snprintf(dir_, sizeof dir_, "%s", dir);
        names_ = (char(*)[kNameLen])calloc(kMax, kNameLen);
        if (!storage::sd_ok()) {
            add("No microSD card", ItemKind::Action, IconId::Sdcard);
        } else if (!names_) {
            add("Not enough memory", ItemKind::Action, IconId::Sdcard);
        } else {
            const int r = storage::list_dir(dir_, [](void *ctx, const char *name, bool is_dir, long, time_t) {
                Card *c = (Card *)ctx;
                const size_t l = strlen(name);
                const bool ir = l > 3 && !icmp(name + l - 3, ".ir");
                if (name[0] == '.' || (!is_dir && !ir) || l + 2 > (size_t)kNameLen) return true;
                if (c->n_ >= kMax) { c->more_ = true; return false; }
                snprintf(c->names_[c->n_], kNameLen, "%s%s", name, is_dir ? "/" : "");
                c->n_++;
                return true;
            }, this);
            qsort(names_, (size_t)n_, kNameLen, [](const void *a, const void *b) {
                const char *x = (const char *)a, *y = (const char *)b;
                const bool dx = x[strlen(x) - 1] == '/', dy = y[strlen(y) - 1] == '/';
                if (dx != dy) return dx ? -1 : 1;  // folders first
                return icmp(x, y);
            });
            for (int i = 0; i < n_; i++) {
                const bool d = names_[i][strlen(names_[i]) - 1] == '/';
                add(names_[i], d ? ItemKind::Submenu : ItemKind::Action, d ? IconId::Files : IconId::Infrared);
            }
            if (r < 0) add("Folder missing: /sd/janus/remotes", ItemKind::Action, IconId::Info);
            else if (!n_) add("No .ir files here yet", ItemKind::Action, IconId::Info);
            if (more_) add("(more files not shown)", ItemKind::Action, IconId::Info);
        }
        set_callbacks(this, [](void *ctx, int i) { ((Card *)ctx)->open(i); });
    }
    ~Card() override { free(names_); }

private:
    void open(int i)
    {
        if (i >= n_) {
            toast("Copy Flipper .ir files to /sd/janus/remotes", 3000);
            return;
        }
        char path[160];
        snprintf(path, sizeof path, "%s/%s", dir_, names_[i]);
        const size_t l = strlen(path);
        if (path[l - 1] == '/') {
            path[l - 1] = 0;
            push(new Card(path));
            return;
        }
        char err[64];
        open_source(source_file(path, err, sizeof err), err);
    }

    static constexpr int kMax = 64, kNameLen = 48;
    char dir_[128];
    char (*names_)[kNameLen] = nullptr;
    int n_ = 0;
    bool more_ = false;
};

// ---------------- home ----------------
class Home : public ListScreen {
public:
    Home() : ListScreen("Remote", kSaved + 8) {}
    ~Home() override { release(); }

    void enter() override
    {
        const int old_ns = ns_;
        int keep = selected();
        clear();
        ns_ = 0;
        for (int i = 0; i < kSaved; i++) {
            char s[96];
            if (!saved_get(i, s, sizeof s)) continue;
            slot_[ns_] = i;
            saved_label(s, lab_[ns_], sizeof lab_[ns_]);
            add(lab_[ns_], ItemKind::Submenu, IconId::Check, ns_ == 0 ? "saved" : nullptr);
            ns_++;
        }
        add("Find my TV", ItemKind::Submenu, IconId::Infrared, "try codes");
        add("Pick a brand", ItemKind::Submenu, IconId::Infrared, "280 brands");
        add("Universal", ItemKind::Submenu, IconId::Power, "all codes");
        add("Macros", ItemKind::Submenu, IconId::Timer, "button chains");
        add("Roku", ItemKind::Submenu, IconId::Wifi, "over Wi-Fi");
        add("From microSD", ItemKind::Submenu, IconId::Sdcard, ".ir files");
        add("About codes", ItemKind::Action, IconId::Info);
        char v[24];
        int nb = 0;
        for (int c = 0; c < irdb::cat_count(); c++) nb += irdb::brand_count(c);
        snprintf(brands_, sizeof brands_, "%d brands", nb);
        set_value(ns_ + 1, brands_);
        (void)v;
        set_callbacks(this, [](void *ctx, int i) { ((Home *)ctx)->open(i); });
        if (!built_) keep = 0;
        else if (keep >= old_ns) keep += ns_ - old_ns;  // stay on the same menu entry when My remotes grew or shrank
        built_ = true;
        if (keep >= 0 && keep < count()) set_selected(keep);
    }

    bool key(const KeyEvent &e) override
    {
        if ((e.flags & KF_DOWN) && (e.key == K_DEL || e.ch == 'd' || e.ch == 'D') && selected() < ns_) {
            static const char *const btn[] = {"Remove", "Keep"};
            del_ = selected();
            push(new DialogScreen("Remove remote?", "It leaves My remotes. Files on the card are not touched.", btn, 2,
                                  [](void *ctx, int choice) {
                                      Home *h = (Home *)ctx;
                                      if (choice == 0) { saved_remove(h->slot_[h->del_]); h->enter(); }
                                  },
                                  this, 1));
            return true;
        }
        return ListScreen::key(e);
    }

private:
    void open(int i)
    {
        if (i < ns_) {
            char s[96], err[64];
            saved_get(slot_[i], s, sizeof s);
            open_source(source_saved(s, err, sizeof err), err);
            return;
        }
        switch (i - ns_) {
            case 0: push(make_scan()); break;
            case 1: push(new Cats()); break;
            case 2: push(make_universal()); break;
            case 3: push(make_macros()); break;
            case 4: push(make_roku()); break;
            case 5: push(make_card()); break;
            default: {
                static const char *const ok[] = {"OK"};
                push(new DialogScreen("About codes",
                                      "Codes: Flipper-IRDB (CC0, public domain) by its contributors. Send only: the IR LED "
                                      "is on the top edge and there is no IR receiver, so it cannot learn a remote.",
                                      ok, 1, nullptr, nullptr));
                break;
            }
        }
    }

    int ns_ = 0, del_ = 0, slot_[kSaved];
    bool built_ = false;
    char lab_[kSaved][44];
    char brands_[16];
};

}  // namespace

Screen *make_brands(int cat) { return new Brands(cat); }
Screen *make_card() { return new Card(kDir); }

}  // namespace studio::remote

namespace studio {
jx::ui::Screen *make_remote() { return new remote::Home(); }
}  // namespace studio
