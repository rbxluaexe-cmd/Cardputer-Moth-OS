// Timetable data model, text file format and the in-RAM cache shared by the Timetable app and the home subtitle.
// Platform-free (no hal / FreeRTOS). The file format is documented at the top of timetable_store.cpp.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace school::tt {

constexpr int kMaxPeriods = 10;
constexpr int kMaxSubjects = 24;
constexpr int kDays = 6;          // Monday .. Saturday (index 0..5)
constexpr int kNameLen = 20;
constexpr int kCodeLen = 4;
constexpr int kRoomLen = 10;
constexpr int kPaletteSize = 8;
constexpr uint8_t kNone = 255;    // "no subject" (free period)
constexpr const char *kPath = "/data/school/timetable.txt";

struct Period {
    uint16_t start, end;          // minutes since midnight
};
struct Subject {
    uint8_t used;
    uint8_t color;                // 0..7
    char name[kNameLen + 1];
    char code[kCodeLen + 1];
    char room[kRoomLen + 1];      // default room
};
struct Lesson {
    uint8_t subject;              // subject id (slot) or kNone
    char room[kRoomLen + 1];      // room override ("" = use the subject's room)
};
struct Data {
    uint8_t saturday;             // 1 = Saturday is a school day
    uint8_t nperiods;             // 1..kMaxPeriods
    Period periods[kMaxPeriods];
    Subject subjects[kMaxSubjects];
    Lesson lessons[kDays][kMaxPeriods];
};

// ---- pure functions (parser, serializer, helpers) ----
void set_defaults(Data &d);
// Parses the text format. Returns the number of recognised lines (0 = not a timetable file). Never fails otherwise.
int parse(Data &d, const char *text, size_t len);
size_t serialize(const Data &d, char *out, size_t cap);
void make_code(const char *name, char *code5);              // "Ed. Fisica" -> "EF"
void sanitize(char *s, size_t maxlen);                      // trims, drops '|' and control chars, limits to maxlen bytes
int subject_count(const Data &d);
int lessons_using(const Data &d, int subject);              // cells that use a subject
int lesson_count(const Data &d);                            // all non-free cells
const char *room_of(const Data &d, int day, int period);   // override or subject default ("" if none)
int school_days(const Data &d);                             // 5 or 6

// "Now" logic for one day (0 = Monday) at a given second of the day.
enum class Phase : uint8_t { NoLessons, Before, InLesson, Break, After };
struct NowInfo {
    Phase phase;
    int cur;        // period index of the running lesson (InLesson), else -1
    int next;       // period index of the next lesson (Before/InLesson/Break), else -1
    int first;      // first lesson of the day, -1 if none
    int secs_left;  // InLesson: until it ends; Break/Before: until `next` starts
};
NowInfo now_info(const Data &d, int day, int sec_of_day);
// First lesson of the next school day after `day` (looks up to a week ahead). Returns false if there is none.
bool next_day_first(const Data &d, int day, int *out_day, int *out_period);

// ---- singleton cache backed by the file ----
Data &data();                     // loads on first use
bool exists();                    // the file exists (otherwise the welcome screen shows)
bool configured();                // at least one lesson is set
uint32_t revision();              // bumps on every change
bool save();                      // atomic write; false on failure (the caller shows a message)
void reload();                    // forget the cache (re-read on next use)
void clear_all();                 // delete the file, back to defaults
bool take_damage_notice();        // true once after a damaged file was set aside
void mark_changed();              // revision++ (data() was edited in place; save() is separate)

// edits (each saves; return false when saving failed)
bool set_lesson(int day, int period, int subject, const char *room_override);
int add_subject(const char *name);               // returns id or -1 (full)
bool delete_subject(int id);                     // clears its lessons
bool remove_period(int idx);                     // shifts lessons up
bool set_period(int idx, int start, int end);
bool add_period();
bool set_saturday(bool on);

}  // namespace school::tt
