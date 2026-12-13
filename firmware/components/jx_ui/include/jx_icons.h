// JANUS vector icon set. Original glyphs drawn from Canvas primitives (lines, arcs, round rects, polygons)
// on a 24-unit grid, so they scale to any size, rotate and animate. Platform-free.
#pragma once
#include "jx_ui.h"

namespace jx::ui {

enum class IconId : uint8_t {
    None = 0,
    Notes, Calculator, Timer, Timetable, Reminder, Clock, Alarm, Settings,
    Wifi, Bluetooth, Infrared, Sensor, Gpio, Media, Music, Video, Games,
    Code, Cube3d, Scratch, Microbit, Files, Usb, Battery, Moon, Power, Sleep,
    Swap, Info, Back, Check, Cross, Plus, Trash, Edit, Sdcard, Sun, School, Studio,
    Count
};

// Draws icon `id` centred on (cx,cy), fitting a size x size box.
//  style: Line = 1.5 px strokes at 24 px (grows slowly with size); Solid = filled silhouettes with cut-outs.
//  t:     seconds, drives the subtle idle animation (t == 0 draws the resting pose; it is always valid).
//  cut:   colour used for cut-outs / fades (the colour BEHIND the icon). -1 = theme().bg.
//  rot_deg: optional rotation around the centre (clockwise).
void icon(Canvas &c, IconId id, float cx, float cy, float size, Color col, IconStyle style,
          float t = 0, int cut = -1, float rot_deg = 0);

// Same, using the active theme's icon style.
inline void icon(Canvas &c, IconId id, float cx, float cy, float size, Color col, float t = 0, int cut = -1)
{
    icon(c, id, cx, cy, size, col, theme().icons, t, cut, 0);
}

const char *icon_name(IconId id);

}  // namespace jx::ui
