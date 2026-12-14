#include "notes_editor.h"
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

class NoteEditor : public Screen {
public:
    explicit NoteEditor(const char *path) : ta_(notes::kMaxBytes, kMaxLines)
    {
        path_[0] = 0;
        title_[0] = 0;
        ta_.set_tab_spaces(2);
        if (!ta_.ok()) {
            ro_ = true;
            toast("Out of memory");
            return;
        }
        if (path) {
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

    // Leaving in any way (Esc, G0 straight home) keeps what was typed.
    ~NoteEditor() override { save(); }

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
            if (!save()) toast("Could not save");
            invalidate();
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
                if (!save() && !was_failed) toast("Could not save: storage is full");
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
        if (title_[0]) c.textFit(fs, title_x, a.y - 1, title_w, title_, th.text);
        else c.textFit(fs, title_x, a.y - 1, title_w, "New note", th.text_dim);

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
            if (storage::data_ok() && storage::ensure_dir(notes::kDir) && notes::new_name(false, name, sizeof name))
                notes::path_of(false, name, path_, sizeof path_);
        }
        if (!path_[0] || !storage::write_atomic(path_, ta_.text(), n)) {
            // Internal storage full (or broken): keep the note on the microSD card instead.
            if (!move_to_sd(n)) {
                failed_ = true;
                return false;
            }
        }
        exists_ = true;
        dirty_ = false;
        failed_ = false;
        flash_ms_ = kSavedFlashMs;
        notes::bump();
        return true;
    }

    bool move_to_sd(size_t n)
    {
        if (strncmp(path_, notes::kSdDir, strlen(notes::kSdDir)) == 0 && path_[0]) return false;  // already there
        char name[24], sd[sizeof path_];
        if (!storage::sd_ok() || !storage::ensure_dir(notes::kSdDir) || !notes::new_name(true, name, sizeof name)) return false;
        notes::path_of(true, name, sd, sizeof sd);
        if (!storage::write_atomic(sd, ta_.text(), n)) return false;
        if (exists_ && path_[0]) storage::remove(path_);  // the old internal copy: the card has the newer text
        snprintf(path_, sizeof path_, "%s", sd);
        toast("Internal storage full: saved on the microSD card");
        return true;
    }

    void close()
    {
        if (!save()) {
            static const char *const btn[] = {"Keep editing", "Discard"};
            push(new DialogScreen("Could not save", "The storage is full or not available. Your text is still here.",
                                  btn, 2, [](void *ctx, int choice) {
                                      auto *self = (NoteEditor *)ctx;
                                      if (choice == 1) {  // discard and leave
                                          self->dirty_ = false;
                                          pop();
                                      }
                                  }, this, 0),
                 Transition::Fade);
            return;
        }
        pop();
    }

    TextArea ta_;
    Rect view_ = {20, 30, 212, 102};
    char path_[96];
    char title_[40];
    int words_ = 0;
    bool dirty_ = false, failed_ = false, ro_ = false, exists_ = false, created_here_ = false, meta_dirty_ = false;
    uint32_t autosave_ms_ = 0, flash_ms_ = 0, meta_ms_ = 0;
};

}  // namespace

Screen *make_note_editor(const char *path) { return new NoteEditor(path); }

}  // namespace school
