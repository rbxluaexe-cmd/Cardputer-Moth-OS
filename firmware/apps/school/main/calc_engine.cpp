// Calculator engine, see calc_engine.h.
#include "calc_engine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace calc {

Context::Context() : vars(), set_mask(0), ans(0), deg(true)
{
    for (int i = 0; i < 26; i++) vars[i] = 0;
}

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxTokens = 100;   // the UI limits input to 95 characters; keeps the stack use of evaluate() near 2.4 KB
constexpr int kMaxDepth = 40;    // nesting limit (parentheses count twice); bounds the recursion depth on the device

// ------------------------------------------------------------------ words
enum Fn : uint8_t {
    F_SIN, F_COS, F_TAN, F_ASIN, F_ACOS, F_ATAN, F_SINH, F_COSH, F_TANH, F_SQRT, F_CBRT, F_LN, F_LOG, F_LOG2,
    F_EXP, F_ABS, F_ROUND, F_FLOOR, F_CEIL, F_NCR, F_NPR, F_MOD, F_ROOT
};
enum Const : uint8_t { C_PI, C_E, C_ANS };

struct Word {
    const char *name;
    bool is_const;
    uint8_t id;
    uint8_t min_args, max_args;
};
const Word kWords[] = {
    {"sin", false, F_SIN, 1, 1},     {"cos", false, F_COS, 1, 1},     {"tan", false, F_TAN, 1, 1},
    {"asin", false, F_ASIN, 1, 1},   {"acos", false, F_ACOS, 1, 1},   {"atan", false, F_ATAN, 1, 1},
    {"sinh", false, F_SINH, 1, 1},   {"cosh", false, F_COSH, 1, 1},   {"tanh", false, F_TANH, 1, 1},
    {"sqrt", false, F_SQRT, 1, 1},   {"cbrt", false, F_CBRT, 1, 1},   {"ln", false, F_LN, 1, 1},
    {"log", false, F_LOG, 1, 1},     {"log2", false, F_LOG2, 1, 1},   {"exp", false, F_EXP, 1, 1},
    {"abs", false, F_ABS, 1, 1},     {"round", false, F_ROUND, 1, 2}, {"floor", false, F_FLOOR, 1, 1},
    {"ceil", false, F_CEIL, 1, 1},   {"ncr", false, F_NCR, 2, 2},     {"npr", false, F_NPR, 2, 2},
    {"mod", false, F_MOD, 2, 2},     {"root", false, F_ROOT, 2, 2},   {"pi", true, C_PI, 0, 0},
    {"e", true, C_E, 0, 0},          {"ans", true, C_ANS, 0, 0},
};
constexpr int kWordCount = (int)(sizeof kWords / sizeof kWords[0]);

// ------------------------------------------------------------------ tokens
enum TK : uint8_t { T_NUM, T_FUNC, T_CONST, T_VAR, T_OP, T_END };
struct Tok {
    TK k;
    char op;      // for T_OP
    uint8_t id;   // function / constant / variable index
    int pos;
    double num;
};

inline bool is_digit(char c) { return c >= '0' && c <= '9'; }
inline bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

struct TokResult {
    Err err = Err::None;
    int pos = 0;
};

bool push(Tok *t, int &n, TK k, char op, uint8_t id, int pos, double num, TokResult &r)
{
    if (n >= kMaxTokens - 1) {
        r.err = Err::Syntax;
        r.pos = pos;
        return false;
    }
    t[n].k = k;
    t[n].op = op;
    t[n].id = id;
    t[n].pos = pos;
    t[n].num = num;
    n++;
    return true;
}

// Splits a run of letters s[i..j) into words (longest match first) and single-letter variables.
bool tok_letters(const char *s, int i, int j, int &consumed_to, Tok *t, int &n, TokResult &r)
{
    int p = i;
    consumed_to = j;
    while (p < j) {
        int best = -1, bestlen = 0;
        for (int w = 0; w < kWordCount; w++) {
            int len = (int)strlen(kWords[w].name);
            if (len <= bestlen || p + len > j) continue;
            int k = 0;
            while (k < len && lower(s[p + k]) == kWords[w].name[k]) k++;
            if (k == len) {
                best = w;
                bestlen = len;
            }
        }
        if (best >= 0) {
            const Word &w = kWords[best];
            if (w.id == F_LOG && !w.is_const && p + 3 == j) {
                // log2( and log10( : the digits follow the letters
                if (s[j] == '2' && s[j + 1] == '(') {
                    if (!push(t, n, T_FUNC, 0, F_LOG2, p, 0, r)) return false;
                    consumed_to = j + 1;
                    return true;
                }
                if (s[j] == '1' && s[j + 1] == '0' && s[j + 2] == '(') {
                    if (!push(t, n, T_FUNC, 0, F_LOG, p, 0, r)) return false;
                    consumed_to = j + 2;
                    return true;
                }
            }
            if (!push(t, n, w.is_const ? T_CONST : T_FUNC, 0, w.id, p, 0, r)) return false;
            p += bestlen;
        } else {
            char c = lower(s[p]);
            if (!push(t, n, T_VAR, 0, (uint8_t)(c - 'a'), p, 0, r)) return false;
            p++;
        }
    }
    return true;
}

bool tokenize(const char *s, Tok *t, int &n, TokResult &r)
{
    n = 0;
    int i = 0;
    while (s[i]) {
        unsigned char c = (unsigned char)s[i];
        if (c == ' ' || c == '\t') {
            i++;
            continue;
        }
        if (is_digit((char)c) || c == '.') {
            int start = i, digits = 0;
            while (is_digit(s[i])) { i++; digits++; }
            if (s[i] == '.') {
                i++;
                while (is_digit(s[i])) { i++; digits++; }
            }
            if (digits == 0 || s[i] == '.') {
                r.err = Err::Syntax;
                r.pos = (digits == 0) ? start : i;
                return false;
            }
            if ((s[i] == 'e' || s[i] == 'E') &&
                (is_digit(s[i + 1]) || ((s[i + 1] == '+' || s[i + 1] == '-') && is_digit(s[i + 2])))) {
                i += 2;
                while (is_digit(s[i])) i++;
            }
            char buf[64];
            int len = i - start;
            if (len >= (int)sizeof buf) {
                r.err = Err::Syntax;
                r.pos = start;
                return false;
            }
            memcpy(buf, s + start, (size_t)len);
            buf[len] = 0;
            double v = strtod(buf, nullptr);
            if (!(v == v) || v > 1e308) {
                r.err = Err::TooBig;
                r.pos = start;
                return false;
            }
            if (!push(t, n, T_NUM, 0, 0, start, v, r)) return false;
            continue;
        }
        if (is_alpha((char)c)) {
            int j = i;
            while (is_alpha(s[j])) j++;
            int to;
            if (!tok_letters(s, i, j, to, t, n, r)) return false;
            i = to;
            continue;
        }
        char op = 0;
        int adv = 1;
        switch (c) {
            case '+': case '-': case '*': case '/': case '^': case '!': case '%': case '(': case ')':
            case ',': case '=':
                op = (char)c;
                break;
            case ':': op = '/'; break;
            case ';': op = ','; break;
            case '[': case '{': op = '('; break;
            case ']': case '}': op = ')'; break;
            default: break;
        }
        if (!op && c == 0xC3 && (unsigned char)s[i + 1] == 0x97) { op = '*'; adv = 2; }       // x
        if (!op && c == 0xC3 && (unsigned char)s[i + 1] == 0xB7) { op = '/'; adv = 2; }       // division sign
        if (!op && c == 0xCF && (unsigned char)s[i + 1] == 0x80) {                           // pi
            if (!push(t, n, T_CONST, 0, C_PI, i, 0, r)) return false;
            i += 2;
            continue;
        }
        if (!op) {
            r.err = Err::Syntax;
            r.pos = i;
            return false;
        }
        if (!push(t, n, T_OP, op, 0, i, 0, r)) return false;
        i += adv;
    }
    return true;
}

// ------------------------------------------------------------------ math helpers
double snap_trig(double v, double arg)
{
    if (fabs(v) < 2e-15 && fabs(arg) > 1e-3) return 0;
    double r = nearbyint(v * 1e12) / 1e12;
    if (fabs(v - r) < 1e-15) return r;
    return v;
}

bool is_int(double x) { return fabs(x - nearbyint(x)) < 1e-9; }

// ------------------------------------------------------------------ parser
struct Parser {
    const Tok *t;
    const Context &ctx;
    int i = 0;
    int depth = 0;
    bool err = false;         // hard (syntax) error: stops everything
    int epos = 0;
    Err derr = Err::None;     // deferred math error: parsing goes on so a later syntax error still wins
    int dpos = 0;
    char dvar = 0;

    Parser(const Tok *tk, const Context &c) : t(tk), ctx(c) {}

    const Tok &cur() const { return t[i]; }
    bool is_op(char c) const { return t[i].k == T_OP && t[i].op == c; }
    void fail(int pos)
    {
        if (!err) {
            err = true;
            epos = pos;
        }
    }
    void soft(Err e, int pos, char var = 0)
    {
        if (derr == Err::None) {
            derr = e;
            dpos = pos;
            dvar = var;
        }
    }
    double chk(double v, int pos)
    {
        if (v != v) {
            soft(Err::Math, pos);
            return 0;
        }
        if (isinf(v)) {
            soft(Err::TooBig, pos);
            return 0;
        }
        return v;
    }
    bool starts_primary() const
    {
        const Tok &k = t[i];
        return k.k == T_NUM || k.k == T_FUNC || k.k == T_CONST || k.k == T_VAR || (k.k == T_OP && k.op == '(');
    }

    double addsub()
    {
        double v = muldiv();
        while (!err) {
            if (is_op('+') || is_op('-')) {
                bool plus = t[i].op == '+';
                int pos = t[i].pos;
                i++;
                double r = muldiv();
                v = chk(plus ? v + r : v - r, pos);
            } else {
                break;
            }
        }
        return err ? 0 : v;
    }

    double muldiv()
    {
        double v = unary();
        while (!err) {
            if (is_op('*') || is_op('/')) {
                bool mul = t[i].op == '*';
                int pos = t[i].pos;
                i++;
                double r = unary();
                if (mul) {
                    v = chk(v * r, pos);
                } else if (r == 0) {
                    soft(Err::DivZero, pos);
                    v = 0;
                } else {
                    v = chk(v / r, pos);
                }
            } else if (starts_primary()) {
                if (i > 0 && t[i - 1].k == T_NUM && t[i].k == T_NUM) {
                    fail(t[i].pos);
                    return 0;
                }
                int pos = t[i].pos;
                double r = power();
                v = chk(v * r, pos);
            } else {
                break;
            }
        }
        return err ? 0 : v;
    }

    double unary()
    {
        if (++depth > kMaxDepth) {
            fail(t[i].pos);
            depth--;
            return 0;
        }
        double v;
        if (is_op('-')) {
            i++;
            v = -unary();
        } else if (is_op('+')) {
            i++;
            v = unary();
        } else {
            v = power();
        }
        depth--;
        return err ? 0 : v;
    }

    double power()
    {
        double b = postfix();
        if (!err && is_op('^')) {
            int pos = t[i].pos;
            i++;
            double e = unary();
            if (err) return 0;
            if (b == 0 && e < 0) {
                soft(Err::DivZero, pos);
                return 0;
            }
            if (b < 0 && !is_int(e)) {
                soft(Err::Math, pos);
                return 0;
            }
            return chk(pow(b, e), pos);
        }
        return b;
    }

    double factorial(double v, int pos)
    {
        if (v < 0 || !is_int(v)) {
            soft(Err::Math, pos);
            return 0;
        }
        double n = nearbyint(v);
        if (n > 170) {
            soft(Err::TooBig, pos);
            return 0;
        }
        double r = 1;
        for (int k = 2; k <= (int)n; k++) r *= k;
        return r;
    }

    double postfix()
    {
        double v = primary();
        while (!err) {
            if (is_op('!')) {
                int pos = t[i].pos;
                i++;
                v = factorial(v, pos);
            } else if (is_op('%')) {
                i++;
                v = v / 100.0;
            } else {
                break;
            }
        }
        return err ? 0 : v;
    }

    double primary()
    {
        if (++depth > kMaxDepth) {
            fail(t[i].pos);
            depth--;
            return 0;
        }
        double v = 0;
        const Tok &k = t[i];
        switch (k.k) {
            case T_NUM:
                i++;
                v = k.num;
                break;
            case T_CONST:
                i++;
                v = (k.id == C_PI) ? kPi : (k.id == C_E) ? 2.718281828459045 : ctx.ans;
                break;
            case T_VAR:
                i++;
                if (ctx.set_mask & (1u << k.id)) v = ctx.vars[k.id];
                else soft(Err::UnknownVar, k.pos, (char)('a' + k.id));
                break;
            case T_OP:
                if (k.op == '(') {
                    i++;
                    v = addsub();
                    if (!err) {
                        if (is_op(')')) i++;
                        else if (cur().k != T_END) fail(cur().pos);
                    }
                } else {
                    fail(k.pos);
                }
                break;
            case T_FUNC:
                v = func();
                break;
            default:
                fail(k.pos);
                break;
        }
        depth--;
        return err ? 0 : v;
    }

    double func()
    {
        const Tok &ft = t[i];
        const Word *w = nullptr;
        for (int q = 0; q < kWordCount; q++)
            if (!kWords[q].is_const && kWords[q].id == ft.id) {
                w = &kWords[q];
                break;
            }
        if (!w) {
            fail(ft.pos);
            return 0;
        }
        i++;
        double a[3] = {0, 0, 0};
        int na = 0;
        if (is_op('(')) {
            i++;
            for (;;) {
                if (na >= 3) {
                    fail(cur().pos);
                    return 0;
                }
                a[na++] = addsub();
                if (err) return 0;
                if (is_op(',')) {
                    i++;
                    continue;
                }
                break;
            }
            if (is_op(')')) i++;
            else if (cur().k != T_END) {
                fail(cur().pos);
                return 0;
            }
        } else {
            if (w->max_args != 1) {
                fail(cur().pos);
                return 0;
            }
            a[na++] = unary();
            if (err) return 0;
        }
        if (na < w->min_args || na > w->max_args) {
            fail(ft.pos);
            return 0;
        }
        return call(ft.id, a, na, ft.pos);
    }

    double do_sin(double x, bool cosine)
    {
        double v;
        if (ctx.deg) {
            double r = fmod(x, 360.0);
            if (r < 0) r += 360.0;
            double k = r / 90.0;
            if (k == floor(k)) {
                static const double ts[4] = {0, 1, 0, -1}, tc[4] = {1, 0, -1, 0};
                return cosine ? tc[(int)k & 3] : ts[(int)k & 3];
            }
            v = cosine ? cos(r * (kPi / 180.0)) : sin(r * (kPi / 180.0));
        } else {
            v = cosine ? cos(x) : sin(x);
        }
        return snap_trig(v, x);
    }

    double call(uint8_t id, const double *a, int na, int pos)
    {
        double x = a[0], v = 0;
        switch (id) {
            case F_SIN: v = do_sin(x, false); break;
            case F_COS: v = do_sin(x, true); break;
            case F_TAN:
                if (ctx.deg) {
                    double r = fmod(x, 180.0);
                    if (r < 0) r += 180.0;
                    if (r == 90.0) {
                        soft(Err::Math, pos);
                        return 0;
                    }
                    if (r == 0) return 0;
                    v = snap_trig(tan(r * (kPi / 180.0)), x);
                } else {
                    if (fabs(cos(x)) < 1e-15) {
                        soft(Err::Math, pos);
                        return 0;
                    }
                    v = snap_trig(tan(x), x);
                }
                break;
            case F_ASIN:
            case F_ACOS:
                if (x > 1 || x < -1) {
                    soft(Err::Math, pos);
                    return 0;
                }
                v = (id == F_ASIN) ? asin(x) : acos(x);
                if (ctx.deg) v *= 180.0 / kPi;
                v = snap_trig(v, 1);
                break;
            case F_ATAN:
                v = atan(x);
                if (ctx.deg) v *= 180.0 / kPi;
                v = snap_trig(v, 1);
                break;
            case F_SINH: v = sinh(x); break;
            case F_COSH: v = cosh(x); break;
            case F_TANH: v = tanh(x); break;
            case F_SQRT:
                if (x < 0) {
                    soft(Err::Math, pos);
                    return 0;
                }
                v = sqrt(x);
                break;
            case F_CBRT: v = cbrt(x); break;
            case F_LN:
            case F_LOG:
            case F_LOG2:
                if (x <= 0) {
                    soft(Err::Math, pos);
                    return 0;
                }
                v = (id == F_LN) ? log(x) : (id == F_LOG) ? log10(x) : log2(x);
                break;
            case F_EXP: v = exp(x); break;
            case F_ABS: v = fabs(x); break;
            case F_ROUND:
                if (na == 2) {
                    if (!is_int(a[1]) || a[1] < 0 || a[1] > 12) {
                        soft(Err::Math, pos);
                        return 0;
                    }
                    double sc = pow(10.0, nearbyint(a[1]));
                    v = round(x * sc) / sc;
                } else {
                    v = round(x);
                }
                break;
            case F_FLOOR: v = floor(x); break;
            case F_CEIL: v = ceil(x); break;
            case F_NCR:
            case F_NPR: {
                double n = a[0], r = a[1];
                if (n < 0 || r < 0 || !is_int(n) || !is_int(r) || r > n + 1e-9) {
                    soft(Err::Math, pos);
                    return 0;
                }
                n = nearbyint(n);
                r = nearbyint(r);
                if (id == F_NCR && r > n - r) r = n - r;
                if ((id == F_NCR && r > 1100) || (id == F_NPR && r > 200)) {
                    soft(Err::TooBig, pos);
                    return 0;
                }
                double res = 1;
                for (double k = 1; k <= r; k++) {
                    if (id == F_NCR) res = res * (n - r + k) / k;
                    else res = res * (n - k + 1);
                    if (isinf(res)) break;
                }
                if (id == F_NCR && res < 1e15) res = nearbyint(res);
                v = res;
                break;
            }
            case F_MOD: {
                double b = a[1];
                if (b == 0) {
                    soft(Err::DivZero, pos);
                    return 0;
                }
                v = fmod(x, b);
                if (v != 0 && ((v < 0) != (b < 0))) v += b;
                break;
            }
            case F_ROOT: {
                double n = a[1];
                if (n == 0) {
                    soft(Err::Math, pos);
                    return 0;
                }
                if (x >= 0) {
                    v = (n == 2) ? sqrt(x) : (n == 3) ? cbrt(x) : pow(x, 1.0 / n);
                } else if (is_int(n) && ((long long)fabs(nearbyint(n)) & 1)) {
                    v = -pow(-x, 1.0 / n);
                } else {
                    soft(Err::Math, pos);
                    return 0;
                }
                double rr = nearbyint(v);
                if (rr != v && isfinite(v) && fabs(rr) < 1e9 && fabs(pow(rr, n) - x) <= 1e-12 * fabs(x)) v = rr;
                break;
            }
            default: break;
        }
        return chk(v, pos);
    }
};

}  // namespace

// ------------------------------------------------------------------ public API
Result evaluate(const char *expr, const Context &ctx)
{
    Result res;
    if (!expr) {
        res.err = Err::Syntax;
        return res;
    }
    size_t len = strlen(expr);
    if (len > (size_t)kMaxExprLen) {
        res.err = Err::Syntax;
        res.pos = kMaxExprLen;
        return res;
    }
    Tok toks[kMaxTokens];
    int n = 0;
    TokResult tr;
    if (!tokenize(expr, toks, n, tr)) {
        res.err = tr.err;
        res.pos = tr.pos;
        return res;
    }
    // trailing '=' ("2+3=") is ignored
    int end_pos = (int)len;
    if (n > 0 && toks[n - 1].k == T_OP && toks[n - 1].op == '=' && !(n == 2 && toks[0].k == T_VAR)) {
        end_pos = toks[n - 1].pos;
        n--;
    }
    toks[n].k = T_END;
    toks[n].op = 0;
    toks[n].id = 0;
    toks[n].pos = end_pos;
    toks[n].num = 0;

    Parser p(toks, ctx);
    if (n >= 2 && toks[0].k == T_VAR && toks[1].k == T_OP && toks[1].op == '=') {
        res.assign = toks[0].id;
        p.i = 2;
    }
    if (p.cur().k == T_END) {
        res.err = Err::Syntax;
        res.pos = p.cur().pos;
        res.assign = -1;
        return res;
    }
    double v = p.addsub();
    if (!p.err && p.cur().k != T_END) p.fail(p.cur().pos);
    if (p.err) {
        res.err = Err::Syntax;
        res.pos = p.epos;
        res.assign = -1;
        return res;
    }
    if (p.derr != Err::None) {
        res.err = p.derr;
        res.pos = p.dpos;
        res.var = p.dvar;
        res.assign = -1;
        return res;
    }
    if (v != v || isinf(v)) {
        res.err = (v != v) ? Err::Math : Err::TooBig;
        res.assign = -1;
        return res;
    }
    if (v == 0) v = 0;  // no negative zero
    res.value = v;
    return res;
}

void error_text(const Result &r, char *out, size_t cap)
{
    const char *m = "";
    switch (r.err) {
        case Err::Syntax: m = "Syntax error"; break;
        case Err::DivZero: m = "Can't divide by zero"; break;
        case Err::Math: m = "Math error"; break;
        case Err::TooBig: m = "Too big"; break;
        case Err::UnknownVar: {
            char b[24];
            snprintf(b, sizeof b, "%c has no value yet", r.var ? r.var : '?');
            snprintf(out, cap, "%s", b);
            return;
        }
        default: break;
    }
    snprintf(out, cap, "%s", m);
}

static void trim_zeros(char *s)
{
    if (!strchr(s, '.')) return;
    size_t l = strlen(s);
    while (l > 0 && s[l - 1] == '0') s[--l] = 0;
    if (l > 0 && s[l - 1] == '.') s[--l] = 0;
}

void format_number(double x, Formatted &f)
{
    f.sci = false;
    f.exp = 0;
    if (!(x == x) || isinf(x) || x == 0) {
        strcpy(f.mant, "0");
        return;
    }
    char b[48];
    snprintf(b, sizeof b, "%.9e", x);
    char *e = strchr(b, 'e');
    int E = e ? atoi(e + 1) : 0;
    if (E >= 10 || E < -6) {
        if (e) *e = 0;
        trim_zeros(b);
        snprintf(f.mant, sizeof f.mant, "%.*s", (int)sizeof f.mant - 1, b);
        f.sci = true;
        f.exp = E;
        return;
    }
    int dec = 9 - E;
    if (dec < 0) dec = 0;
    if (dec > 20) dec = 20;
    snprintf(b, sizeof b, "%.*f", dec, x);
    trim_zeros(b);
    if (strcmp(b, "-0") == 0) strcpy(b, "0");
    snprintf(f.mant, sizeof f.mant, "%s", b);
}

void format_plain(double x, char *out, size_t cap)
{
    Formatted f;
    format_number(x, f);
    if (f.sci) snprintf(out, cap, "%se%d", f.mant, f.exp);
    else snprintf(out, cap, "%s", f.mant);
}

void format_exact(double x, char *out, size_t cap) { snprintf(out, cap, "%.17g", x); }

bool to_fraction(double x, long *num, long *den)
{
    if (!(x == x) || isinf(x) || fabs(x) > 1e9) return false;
    double ax = fabs(x);
    if (ax == floor(ax)) return false;
    double p0 = 0, q0 = 1, p1 = 1, q1 = 0, r = ax;
    double tol = 1e-12 * (ax > 1 ? ax : 1);
    for (int it = 0; it < 40; it++) {
        double a = floor(r);
        double q2 = a * q1 + q0;
        if (q2 > 1000) break;
        double p2 = a * p1 + p0;
        p0 = p1; q0 = q1; p1 = p2; q1 = q2;
        if (q1 > 1 && fabs(ax - p1 / q1) < tol) {
            if (num) *num = (long)(x < 0 ? -p1 : p1);
            if (den) *den = (long)q1;
            return true;
        }
        double fr = r - a;
        if (fr < 1e-15) break;
        r = 1.0 / fr;
    }
    return false;
}

}  // namespace calc
