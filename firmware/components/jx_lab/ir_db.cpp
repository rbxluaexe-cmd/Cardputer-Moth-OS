// Lookups over the generated IR code database (ir_db_data.cpp). Platform-free, no allocation.
#include <string.h>
#include <ctype.h>
#include "jx_irdb.h"

namespace jx::lab::irdb {

namespace {
bool ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    return *a == *b;
}
}  // namespace

int cat_count() { return kDb.n_cats; }
const char *cat_name(int c) { return c >= 0 && c < kDb.n_cats ? str(kDb.cats[c].name) : ""; }
int brand_count(int c) { return c >= 0 && c < kDb.n_cats ? kDb.cats[c].n_brands : 0; }
int brand_index(int c, int i) { return kDb.cats[c].first_brand + i; }
const char *brand_name(int b) { return b >= 0 && b < kDb.n_brands ? str(kDb.brands[b].name) : ""; }
int set_count(int b) { return b >= 0 && b < kDb.n_brands ? kDb.brands[b].n_sets : 0; }
int set_index(int b, int i) { return kDb.brands[b].first_set + i; }
const char *set_model(int s) { return s >= 0 && s < kDb.n_sets ? str(kDb.sets[s].model) : ""; }
int set_brand(int s) { return kDb.sets[s].brand; }
int set_cat(int s) { return kDb.brands[kDb.sets[s].brand].cat; }
int set_buttons(int s) { return s >= 0 && s < kDb.n_sets ? kDb.sets[s].n_btn : 0; }

uint16_t set_button(int s, int i, int *sig)
{
    const Btn &b = kDb.btns[kDb.sets[s].first_btn + i];
    if (sig) *sig = b.sig;
    return b.name;
}

int set_find(int s, int key)
{
    if (s < 0 || s >= kDb.n_sets) return -1;
    const Set &st = kDb.sets[s];
    for (int i = 0; i < st.n_btn; i++)
        if (kDb.btns[st.first_btn + i].name == key) return kDb.btns[st.first_btn + i].sig;
    // a remote with separate on / off buttons: Power falls back to them
    if (key == Power) {
        int on = set_find(s, PowerOn);
        return on >= 0 ? on : set_find(s, PowerOff);
    }
    return -1;
}

const char *key_name(int id) { return id >= 0 && id < kDb.n_names ? str(kDb.names[id]) : "?"; }

IrSignal signal(int i)
{
    const Sig &s = kDb.sigs[i];
    IrSignal o = {};
    o.proto = (IrProto)s.proto;
    o.n = s.n;
    o.a = s.a;
    o.b = s.b;
    o.raw = s.proto == 0xFF ? kDb.raw + s.a : nullptr;
    return o;
}

int universal(int cat, int key, const uint16_t **sigs)
{
    for (int i = 0; i < kDb.n_uni; i++)
        if (kDb.uni[i].cat == cat && kDb.uni[i].key == key) {
            *sigs = kDb.uni_sigs + kDb.uni[i].first;
            return kDb.uni[i].n;
        }
    *sigs = nullptr;
    return 0;
}

int sets_with(int cat, int key, int sig, int *out, int max)
{
    int n = 0;
    const Cat &c = kDb.cats[cat];
    for (int b = c.first_brand; b < c.first_brand + c.n_brands; b++)
        for (int s = kDb.brands[b].first_set; s < kDb.brands[b].first_set + kDb.brands[b].n_sets; s++)
            if (set_find(s, key) == sig) {
                if (n < max) out[n] = s;
                n++;
            }
    return n;
}

int find_brand(int cat, const char *name)
{
    if (cat < 0 || cat >= kDb.n_cats) return -1;
    for (int i = 0; i < kDb.cats[cat].n_brands; i++)
        if (ieq(brand_name(kDb.cats[cat].first_brand + i), name)) return kDb.cats[cat].first_brand + i;
    return -1;
}

int find_set(int b, const char *model)
{
    for (int i = 0; i < set_count(b); i++)
        if (!strcmp(set_model(set_index(b, i)), model)) return set_index(b, i);
    return -1;
}

}  // namespace jx::lab::irdb
