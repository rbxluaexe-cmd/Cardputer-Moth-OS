#include "notes_editor.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"
#include "jx_widgets.h"
#include "notes_store.h"
#include "notes_textarea.h"

namespace school {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr int kHeaderH = 14;
constexpr uint32_t kAutosaveMs = 3000;
constexpr uint32_t kSavedFlashMs = 1800;
constexpr int kMaxLines = 1200;   // visual line cache (2 bytes each)
constexpr const char *kHold = "notes";  // wake lock while typed text exists only in RAM

// Text that could not be saved when its editor closed without a chance to ask (G0 straight home): kept in RAM
// and reopened by the Notes list, so it is never lost. Only exists after a failed save.
struct Rescue {
    char *text = nullptr;
    size_t n = 0;
    char path[96] = "";
    bool created_here = false;
} s_rescue;

// The wake lock goes once nothing unsaved is left in RAM (this editor's text or a rescued one).
void release_hold()
{
    if (!s_rescue.text) jx::power::release(kHold);
}

enum class Fail : uint8_t { None, DataFull, CardFull, NoCard, Error };

class NoteEditor : public Screen {
public:
    explicit NoteEditor(const char *path, bool rescue = false) : ta_(notes::kMaxBytes, kMaxLines)
    {
        path_[0] = 0;
        title_[0] = 0;
        ta_.set_tab_spaces(2);
        if (!ta_.ok()) {
            ro_ = true;
            toast("Out of memory");
            return;  // a pending rescue stays in RAM for the next try
        }
        if (rescue && s_rescue.text) {
            snprintf(path_, sizeof path_, "%s", s_rescue.path);
            ta_.set_text(s_rescue.text, s_rescue.n);
            created_here_ = s_rescue.created_here;
            exists_ = path_[0] && storage::exists(path_);
            free(s_rescue.text);
            s_rescue = Rescue();
            dirty_ = true;
            failed_ = true;  // it could not be saved before; the hold stays until it is
            toast("Unsaved note recovered");
        } else if (path) {
            snprintf(path_, sizeof path_, "%s", path);
            load();
        } else {
            created_here_ = true;
        }
        Rect a = {0, (int16_t)theme().status_h, 240, (int16_t)(135 - theme().status_h)};
        layout(a);
        ta_.doc_end();
        refresh_meta();
    }

    // Leaving in any way (Esc, G0 straight home) keeps what was typed: saved, or if that fails, kept in RAM
    // for the Notes list to reopen (the "notes" wake lock stays on so deep sleep does not wipe it).
    ~NoteEditor() override
    {
        if (save()) { release_hold(); return; }
        if (s_rescue.text || !ta_.ok()) return;
        size_t n = ta_.size();
        char *copy = (char *)malloc(n ? n : 1);
        if (!copy) { release_hold(); return; }  // no RAM even for a copy: nothing more can be done
        memcpy(copy, ta_.text(), n);
        s_rescue.text = copy;
        s_rescue.n = n;
        snprintf(s_rescue.path, sizeof s_rescue.path, "%s", path_);
        s_rescue.created_here = created_here_;
        power::hold(kHold);
    }

    void leave() override { save(); }

    const char *title() const override { return "Notes"; }

    bool key(const KeyEvent &e) override
    {
        if (!(e.flags & (KF_DOWN | KF_REPEAT))) return false;
        if (e.key == K_ESC) {
            if (e.flags & KF_DOWN) close();
            return true;
        }
        if (e.key == 's' && (e.mods & MOD_CTRL)) {   // Ctrl+S: save now
            if (e.flags & KF_DOWN) {
                if (!save()) ask(false);
                invalidate();
            }
            return true;
        }
        TextArea::KeyResult r = ta_.handle_key(e);
        switch (r) {
            case TextArea::KeyResult::Edited:
                dirty_ = true;
                autosave_ms_ = 0;
                meta_dirty_ = true;
                invalidate();
                return true;
            case TextArea::KeyResult::Moved: invalidate(); return true;
            case TextArea::KeyResult::Full:
                if (e.flags & KF_DOWN) toast("Note is full (16 KB)");
                invalidate();
                return true;
            case TextArea::KeyResult::ReadOnly:
                if (e.flags & KF_DOWN) toast("Too big to edit here");
                return true;
            default: return false;
        }
    }

    void update(uint32_t dt) override
    {
        if (ta_.tick(dt)) invalidate();
        if (dirty_ && !ro_) {
            autosave_ms_ += dt;
            if (autosave_ms_ >= kAutosaveMs) {
                autosave_ms_ = 0;
                bool was_failed = failed_;
                // Never a dialog here: it would take the keys being typed. Say it once; Ctrl+S or Esc ask.
                if (!save() && !was_failed) toast(fail_ == Fail::DataFull && sd_offer() ? "Device full. Ctrl+S: save to card"
                                                                                        : fail_text(), 2600);
                invalidate();
            }
        }
        if (flash_ms_) {
            flash_ms_ = dt >= flash_ms_ ? 0 : flash_ms_ - dt;
            if (!flash_ms_) invalidate();
        }
        if (meta_dirty_) {
            meta_ms_ += dt;
            if (meta_ms_ >= 200) refresh_meta();
        }
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        layout(a);
        const bool school = th.icons == IconStyle::Line;

        // ---- header: title, word count, saved state ----
        c.fillRect(a.x, a.y, a.w, kHeaderH, th.bg);
        if (!school) c.hline(a.x, a.y + kHeaderH - 1, a.w, th.line);
        const Font &fs = *th.f_small;
        char right[24];
        Color rc = th.text_dim;
        if (ro_) { snprintf(right, sizeof right, "Read only"); rc = th.warn; }
        else if (failed_) { snprintf(right, sizeof right, "Not saved!"); rc = th.danger; }
        else if (flash_ms_) { snprintf(right, sizeof right, "Saved"); rc = th.ok; }
        else if (words_ == 1) snprintf(right, sizeof right, "1 word");
        else snprintf(right, sizeof right, "%d words", words_);
        const int dot_x = a.x + a.w - 9;
        int rw = Canvas::textWidth(fs, right);
        c.text(fs, dot_x - 7 - rw, a.y - 1, right, rc);
        Color dc = failed_ ? th.danger : (dirty_ ? th.warn : mix(th.line, th.ok, 140));
        c.fillCircle((float)dot_x, (float)(a.y + 6), 2.6f, dc);
        const int title_x = a.x + 8;
        const int title_w = dot_x - 7 - rw - 8 - title_x;
        if (title_[0]) draw_marquee(c, fs, title_x, a.y - 1, title_w, title_, th.text);  // long: scrolls, no "..."
        else c.textClip(fs, title_x, a.y - 1, title_w, "New note", th.text_dim);

        // ---- text ----
        ta_.draw(c, view_, th.text, th.accent);
    }

private:
    // Geometry per face: SCHOOL text sits on the ruled lines (17 px pitch, paper margin at x=14).
    void layout(Rect a)
    {
        const Theme &th = theme();
        const bool school = th.icons == IconStyle::Line;
        const Font *f = school ? th.f_body : th.f_small;
        int pitch, top, x0;
        if (school) {
            pitch = 17;
            top = (30 - a.y) - 17;               // the paper rules are at screen y = 30 + 17k
            while (top < kHeaderH) top += 17;
            x0 = 20;
        } else {
            pitch = f->line_height;
            top = kHeaderH + 1;
            x0 = 8;
        }
        int w = a.w - x0 - 8;
        int rows = (a.h - top) / pitch;
        if (rows < 2) rows = 2;
        ta_.set_font(f);
        ta_.set_view(w, rows * pitch, pitch, 0);
        view_ = {(int16_t)(a.x + x0), (int16_t)(a.y + top), (int16_t)w, (int16_t)(rows * pitch)};
    }

    void load()
    {
        long size = storage::file_size(path_);
        if (size < 0) {  // vanished (deleted on the PC?): start an empty note at the same place
            created_here_ = true;
            toast("Note not found: starting empty");
            return;
        }
        size_t want = size > (long)notes::kMaxBytes ? notes::kMaxBytes : (size_t)size;
        char *tmp = (char *)malloc(want + 1);
        if (!tmp) { ro_ = true; toast("Out of memory"); return; }
        long got = want ? storage::read_all(path_, tmp, want) : 0;
        if (got < 0) { free(tmp); ro_ = true; toast("Could not read the note"); return; }
        size_t n = (size_t)got;
        bool ok = ta_.set_text(tmp, n);
        if (size > (long)notes::kMaxBytes || !ok) {
            ro_ = true;  // never write back a cut-off note
            for (int tries = 0; !ok && n > 0 && tries < 8; tries++) {
                n /= 2;
                ok = ta_.set_text(tmp, n);
            }
            toast("Too big to edit here (16 KB max)");
        }
        free(tmp);
        ta_.set_read_only(ro_);
        exists_ = true;
    }

    void refresh_meta()
    {
        meta_dirty_ = false;
        meta_ms_ = 0;
        words_ = ta_.word_count();
        ta_.first_line(title_, sizeof title_);
        invalidate();
    }

    // Writes the note. A brand-new note with no text is never created; one created in this session that was
    // emptied again is removed (no empty files).
    bool save()
    {
        if (!dirty_ || ro_) return true;
        const size_t n = ta_.size();
        if (created_here_ && !ta_.has_text()) {
            if (exists_) { storage::remove(path_); exists_ = false; notes::bump(); }
            dirty_ = false;
            failed_ = false;
            return true;
        }
        if (!path_[0]) {
            char name[24];
            if (!storage::data_ok() || !storage::ensure_dir(notes::kDir) || !notes::new_name(false, name, sizeof name)) {
                uint64_t fr;
                fail(storage::data_ok() && storage::space(notes::kDir, &fr, nullptr) && fr < 8192 ? Fail::DataFull : Fail::Error, errno);
                return false;
            }
            notes::path_of(false, name, path_, sizeof path_);
        }
        if (!storage::write_atomic(path_, ta_.text(), n)) {
            const int e = storage::last_write_error();
            const bool sd = is_sd(path_);
            if (sd && !storage::sd_ok()) fail(Fail::NoCard, e);
            else if (e == ENOSPC) fail(sd ? Fail::CardFull : Fail::DataFull, e);
            else fail(sd && e == EIO ? Fail::NoCard : Fail::Error, e);
            return false;
        }
        exists_ = true;
        dirty_ = false;
        failed_ = false;
        fail_ = Fail::None;
        flash_ms_ = kSavedFlashMs;
        notes::bump();
        release_hold();
        return true;
    }

    static bool is_sd(const char *p) { return !strncmp(p, "/sd/", 4); }

    void fail(Fail why, int err)
    {
        failed_ = true;
        fail_ = why;
        err_ = err;
        power::hold(kHold);  // the text exists only in RAM now: no deep sleep until it is saved
    }

    // Why the last save failed (short: it ends a toast on a 240 px screen).
    const char *reason()
    {
        switch (fail_) {
            case Fail::DataFull: return "device storage full";
            case Fail::CardFull: return "microSD card full";
            case Fail::NoCard: return "no microSD card";
            default: break;
        }
        snprintf(reason_, sizeof reason_, "write error %d", err_);
        return reason_;
    }

    const char *fail_text()
    {
        snprintf(msg_, sizeof msg_, "Not saved: %s", reason());
        return msg_;
    }

    // The note can go to the card instead: only when it is not already a card note, a card is in and it has room.
    bool sd_offer() const
    {
        if (is_sd(path_) || !storage::sd_ok()) return false;
        uint64_t fr = 0;
        return storage::space("/sd", &fr, nullptr) && fr >= ta_.size() + 65536;
    }

    // Writes the text as a new note on the card and edits that from now on. A copy already on the device is
    // left alone (nothing is ever deleted to make room).
    bool save_to_sd()
    {
        char name[24], p[96];
        if (!storage::ensure_dir(notes::kSdDir) || !notes::new_name(true, name, sizeof name)) return false;
        notes::path_of(true, name, p, sizeof p);
        if (!storage::write_atomic(p, ta_.text(), ta_.size())) return false;
        const bool kept = exists_;
        snprintf(path_, sizeof path_, "%s", p);
        exists_ = true;
        created_here_ = true;
        dirty_ = false;
        failed_ = false;
        fail_ = Fail::None;
        flash_ms_ = kSavedFlashMs;
        notes::bump();
        release_hold();
        toast(kept ? "Saved on SD; device copy kept" : "Saved on microSD", 2600);
        return true;
    }

    // After a failed Ctrl+S (closing = false) or Esc (closing = true): say why, offer the card when the device is
    // full, and when closing let the user throw the text away. Keep editing is always the default.
    void ask(bool closing)
    {
        const bool offer = fail_ == Fail::DataFull && sd_offer();
        static char msg[160];
        if (offer) snprintf(msg, sizeof msg, "Device is full. Save the note on the microSD card?");
        else if (fail_ == Fail::DataFull && storage::sd_ok()) snprintf(msg, sizeof msg, "Device and card are full. Your text is kept.");
        else snprintf(msg, sizeof msg, "Not saved: %s. Your text is kept.", reason());
        const char *btn[3];
        int n = 0;
        btn_act_[n] = 0; btn[n++] = "Keep";
        if (offer) { btn_act_[n] = 1; btn[n++] = closing ? "To SD" : "To card"; }
        if (closing) { btn_act_[n] = 2; btn[n++] = offer ? "Drop" : "Discard"; }
        closing_ = closing;
        push(new DialogScreen("Could not save", msg, btn, n, [](void *ctx, int choice) {
                 auto *self = (NoteEditor *)ctx;
                 if (choice < 0) return;
                 switch (self->btn_act_[choice]) {
                     case 1:
                         if (!self->save_to_sd()) toast("Could not save on the card", 2600);
                         else if (self->closing_) pop();  // saved: leave, as Esc asked
                         self->invalidate();
                         break;
                     case 2:  // discard and leave
                         self->dirty_ = false;
                         release_hold();
                         pop();
                         break;
                     default: break;
                 }
             }, this, 0),
             Transition::Fade);
    }

    void close()
    {
        if (!save()) { ask(true); return; }
        pop();
    }

    TextArea ta_;
    Rect view_ = {20, 30, 212, 102};
    char path_[96];
    char title_[40];
    int words_ = 0;
    bool dirty_ = false, failed_ = false, ro_ = false, exists_ = false, created_here_ = false, meta_dirty_ = false;
    uint32_t autosave_ms_ = 0, flash_ms_ = 0, meta_ms_ = 0;
    Fail fail_ = Fail::None;
    int err_ = 0;
    uint8_t btn_act_[3] = {};
    bool closing_ = false;
    char msg_[64], reason_[24];
};

}  // namespace

Screen *make_note_editor(const char *path) { return new NoteEditor(path); }

bool note_rescue_pending() { return s_rescue.text != nullptr; }

Screen *make_rescued_note_editor() { return new NoteEditor(nullptr, true); }

}  // namespace school
