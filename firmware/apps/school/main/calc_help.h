// Calculator help overlay: keys, functions and symbols. Choosing a function or symbol inserts it.
#pragma once
#include "jx_ui.h"

namespace school {

using CalcInsertFn = void (*)(void *ctx, const char *text);
jx::ui::Screen *make_calc_help(void *ctx, CalcInsertFn insert);

}  // namespace school
