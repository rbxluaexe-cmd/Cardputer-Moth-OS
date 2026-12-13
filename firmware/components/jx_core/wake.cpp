// The earliest thing that must wake the device: an alarm, the countdown timer or a reminder.
#include "jx_core.h"

namespace jx {

time_t next_wake()
{
    time_t best = alarms::next();
    time_t t = timer::end();
    if (t && (!best || t < best)) best = t;
    t = reminders::next();
    if (t && (!best || t < best)) best = t;
    return best;
}

}  // namespace jx
