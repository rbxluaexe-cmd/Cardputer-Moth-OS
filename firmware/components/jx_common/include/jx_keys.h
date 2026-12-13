// Key codes shared by the hardware layer, the UI and the PC simulator (no platform includes).
#pragma once
#include <stdint.h>

namespace jx {

enum Key : uint16_t {
    // printable keys use their unshifted ASCII value ('a', '1', ';', ' ' ...)
    K_NONE = 0,
    K_BACKSPACE = 0x100, K_TAB, K_ENTER, K_FN, K_SHIFT, K_CTRL, K_OPT, K_ALT,
    K_ESC, K_DEL, K_UP, K_DOWN, K_LEFT, K_RIGHT,
    K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_F11, K_F12,
    K_G0,  // the side G0 button
};
enum Mod : uint8_t { MOD_SHIFT = 1, MOD_FN = 2, MOD_CTRL = 4, MOD_ALT = 8, MOD_OPT = 16 };
enum KeyFlag : uint8_t { KF_DOWN = 1, KF_UP = 2, KF_REPEAT = 4, KF_INJECTED = 8, KF_LONG = 16 };

struct KeyEvent {
    uint16_t key;    // Key after Fn resolution (Fn+; -> K_UP, Fn+` -> K_ESC, Fn+1 -> K_F1 ...)
    uint16_t base;   // physical key without Fn resolution
    char ch;         // text character with Shift applied; 0 if none or Fn/Ctrl/Alt/Opt held
    uint8_t mods;    // Mod bits
    uint8_t flags;   // KeyFlag
    uint32_t t_ms;
    bool down() const { return flags & KF_DOWN; }
};

// Navigation meaning of a key. In menus the printed arrows work without Fn (; . , /),
// Enter selects, ` / Backspace / Esc go back. In text fields only Fn+arrows navigate.
enum class Nav : uint8_t { None, Up, Down, Left, Right, Ok, Back, Tab, Home };
inline Nav nav_of(const KeyEvent &e, bool text_mode = false)
{
    if (!(e.flags & KF_DOWN)) return Nav::None;
    switch (e.key) {
        case K_UP: return Nav::Up;
        case K_DOWN: return Nav::Down;
        case K_LEFT: return Nav::Left;
        case K_RIGHT: return Nav::Right;
        case K_ENTER: return Nav::Ok;
        case K_ESC: return Nav::Back;
        case K_TAB: return Nav::Tab;
        case K_G0: return (e.flags & KF_LONG) ? Nav::None : Nav::Home;
        default: break;
    }
    if (text_mode || e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT)) return Nav::None;
    switch (e.key) {
        case ';': return Nav::Up;
        case '.': return Nav::Down;
        case ',': return Nav::Left;
        case '/': return Nav::Right;
        case '`': case K_BACKSPACE: return Nav::Back;
        default: return Nav::None;
    }
}

}  // namespace jx
