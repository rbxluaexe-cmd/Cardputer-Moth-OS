// Unit tests for the calculator engine (firmware/apps/school/main/calc_engine.cpp). Run via calc_test.ps1.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "calc_engine.h"

using namespace calc;

static int g_pass = 0, g_fail = 0;
static Context g_ctx;

static void report(bool ok, const char *what, const char *expr, const char *detail)
{
    if (ok) { g_pass++; return; }
    g_fail++;
    printf("FAIL %s: \"%s\" %s\n", what, expr, detail);
}

// value check (relative 1e-12)
static void val(const char *expr, double expected, bool deg = true)
{
    g_ctx.deg = deg;
    Result r = evaluate(expr, g_ctx);
    char d[128];
    snprintf(d, sizeof d, "-> err=%d pos=%d value=%.17g expected %.17g", (int)r.err, r.pos, r.value, expected);
    double tol = 1e-12 * (fabs(expected) > 1 ? fabs(expected) : 1);
    report(r.err == Err::None && fabs(r.value - expected) <= tol, "value", expr, d);
}
static void err(const char *expr, Err e, int pos = -1, bool deg = true)
{
    g_ctx.deg = deg;
    Result r = evaluate(expr, g_ctx);
    char d[128];
    snprintf(d, sizeof d, "-> err=%d pos=%d expected err=%d pos=%d", (int)r.err, r.pos, (int)e, pos);
    report(r.err == e && (pos < 0 || r.pos == pos), "error", expr, d);
}
static void fmt(double x, const char *expected)
{
    char b[64];
    format_plain(x, b, sizeof b);
    char d[128];
    snprintf(d, sizeof d, "-> got '%s' expected '%s'", b, expected);
    char e[40];
    snprintf(e, sizeof e, "%.17g", x);
    report(strcmp(b, expected) == 0, "format", e, d);
}
static void frac(double x, bool expect, long n = 0, long dd = 0)
{
    long a = 0, b = 0;
    bool ok = to_fraction(x, &a, &b);
    char d[128];
    snprintf(d, sizeof d, "-> got %d %ld/%ld expected %d %ld/%ld", ok, a, b, expect, n, dd);
    char e[40];
    snprintf(e, sizeof e, "%.17g", x);
    report(ok == expect && (!expect || (a == n && b == dd)), "fraction", e, d);
}

static unsigned g_seed = 12345;
static unsigned rnd() { g_seed = g_seed * 1664525u + 1013904223u; return g_seed >> 8; }

int main()
{
    // ---- precedence and basics
    val("1+2", 3);
    val("2+3*4", 14);
    val("(2+3)*4", 20);
    val("10-4-3", 3);
    val("100/10/5", 2);
    val("2^3", 8);
    val("2^3^2", 512);
    val("-2^2", -4);
    val("(-2)^2", 4);
    val("2^-2", 0.25);
    val("2*-3", -6);
    val("--3", 3);
    val("+5", 5);
    val("-3+5", 2);
    val("1.5+2.25", 3.75);
    val(".5+.5", 1);
    val("5.*2", 10);
    val("7 / 2", 3.5);
    val("7:2", 3.5);
    val("2^0.5*2^0.5", 2.0000000000000004);
    val("1e3", 1000);
    val("2.5e-3", 0.0025);
    val("3E2+1", 301);
    val("2e", 2 * 2.718281828459045);
    // ---- postfix
    val("5!", 120);
    val("0!", 1);
    val("3!!", 720);
    val("2^3!", 64);
    val("-3!", -6);
    val("50%", 0.5);
    val("200*10%", 20);
    val("200+10%", 200.1);
    // ---- implicit multiplication
    val("2pi", 2 * 3.14159265358979323846);
    val("3(4+5)", 27);
    val("(1+2)(3+4)", 21);
    val("2sin(30)", 1);
    val("2(3)(4)", 24);
    val("pi pi", 3.14159265358979323846 * 3.14159265358979323846);
    val("2^2(3)", 12);
    val("(2)3", 6);
    val("2e*2", 2 * 2.718281828459045 * 2);
    // ---- constants and brackets
    val("pi", 3.14159265358979323846);
    val("e", 2.718281828459045);
    val("PI*2", 6.28318530717958647692);
    val("[1+2]*{3}", 9);
    // ---- auto close
    val("(1+2", 3);
    val("2*(3+(4", 14);
    val("sin(30", 0.5);
    val("sqrt(16", 4);
    // ---- functions DEG
    val("sin(30)", 0.5);
    val("sin(90)", 1);
    val("sin(180)", 0);
    val("sin(360)", 0);
    val("cos(60)", 0.5);
    val("cos(90)", 0);
    val("cos(0)", 1);
    val("tan(45)", 1);
    val("tan(0)", 0);
    val("sin(-30)", -0.5);
    val("sin(390)", 0.5);
    val("asin(0.5)", 30);
    val("acos(0.5)", 60);
    val("atan(1)", 45);
    val("sin30", 0.5);
    val("sin 30+1", 1.5);
    val("cos(60)^2+sin(60)^2", 1);
    // ---- functions RAD
    val("sin(pi/2)", 1, false);
    val("sin(pi)", 0, false);
    val("cos(pi)", -1, false);
    val("cos(pi/3)", 0.5, false);
    val("tan(pi/4)", 1, false);
    val("asin(1)", 3.14159265358979323846 / 2, false);
    val("atan(1)*4", 3.14159265358979323846, false);
    val("sin(1)", 0.8414709848078965, false);
    // ---- other functions
    val("sinh(0)", 0);
    val("cosh(0)", 1);
    val("tanh(0)", 0);
    val("sqrt(16)", 4);
    val("sqrt(2)^2", 2.0000000000000004);
    val("cbrt(27)", 3);
    val("cbrt(-8)", -2);
    val("ln(e)", 1);
    val("log(1000)", 3);
    val("log10(100)", 2);
    val("log2(8)", 3);
    val("log(2)", 0.3010299956639812);
    val("exp(0)", 1);
    val("exp(1)", 2.718281828459045);
    val("abs(-7.5)", 7.5);
    val("round(2.5)", 3);
    val("round(-2.5)", -3);
    val("round(3.14159,2)", 3.14);
    val("floor(-1.5)", -2);
    val("ceil(1.2)", 2);
    val("nCr(5,2)", 10);
    val("ncr(10,3)", 120);
    val("NCR(6,0)", 1);
    val("nPr(5,2)", 20);
    val("npr(5,5)", 120);
    val("mod(10,3)", 1);
    val("mod(-1,3)", 2);
    val("mod(7.5,2)", 1.5);
    val("root(27,3)", 3);
    val("root(16,4)", 2);
    val("root(-8,3)", -2);
    val("root(2,2)", 1.4142135623730951);
    val("sqrt(abs(-9))", 3);
    val("nCr(5;2)", 10);
    // ---- variables and ans
    {
        g_ctx = Context();
        Result r = evaluate("x=5", g_ctx);
        report(r.err == Err::None && r.assign == 'x' - 'a' && r.value == 5, "assign", "x=5", "bad result");
        g_ctx.vars['x' - 'a'] = 5;
        g_ctx.set_mask |= 1u << ('x' - 'a');
        g_ctx.ans = 7;
        val("x*2", 10);
        val("2x+1", 11);
        val("x^2", 25);
        val("ans+1", 8);
        val("2ans", 14);
        val("x=x+1", 6);
        r = evaluate("y=2x", g_ctx);
        report(r.err == Err::None && r.assign == 'y' - 'a' && r.value == 10, "assign", "y=2x", "bad result");
        err("y", Err::UnknownVar, 0);
        err("e=3", Err::Syntax, 1);
        err("x=", Err::Syntax, 2);
        err("x=y=2", Err::Syntax, 3);
        val("2+3=", 5);
        g_ctx = Context();
    }
    // ---- syntax errors with caret positions
    err("", Err::Syntax, 0);
    err("   ", Err::Syntax, 3);
    err("2+", Err::Syntax, 2);
    err("2+*3", Err::Syntax, 2);
    err("*3", Err::Syntax, 0);
    err("(", Err::Syntax, 1);
    err("()", Err::Syntax, 1);
    err("2)", Err::Syntax, 1);
    err("2 3", Err::Syntax, 2);
    err("1.2.3", Err::Syntax, 3);
    err(".", Err::Syntax, 0);
    err("2$3", Err::Syntax, 1);
    err("sin()", Err::Syntax, 4);
    err("nCr(5)", Err::Syntax, 0);
    err("nCr 5", Err::Syntax, 4);
    err("sin(1,2)", Err::Syntax, 0);
    err("3+4)", Err::Syntax, 3);
    err("2^", Err::Syntax, 2);
    err("2!!!+", Err::Syntax, 5);
    // ---- math errors
    err("1/0", Err::DivZero, 1);
    err("5/(3-3)", Err::DivZero, 1);
    err("0^-1", Err::DivZero);
    err("mod(5,0)", Err::DivZero);
    err("sqrt(-1)", Err::Math, 0);
    err("ln(0)", Err::Math, 0);
    err("log(-5)", Err::Math);
    err("asin(2)", Err::Math);
    err("acos(-1.5)", Err::Math);
    err("tan(90)", Err::Math);
    err("tan(pi/2)", Err::Math, -1, false);
    err("(-8)^(1/3)", Err::Math);
    err("(-1)!", Err::Math);
    err("2.5!", Err::Math);
    err("nCr(3,5)", Err::Math);
    err("root(-4,2)", Err::Math);
    // ---- too big
    err("171!", Err::TooBig);
    err("10^400", Err::TooBig);
    err("exp(1000)", Err::TooBig);
    err("1e999", Err::TooBig);
    err("nPr(1000,500)", Err::TooBig);
    // syntax wins over a pending math error
    err("1/0+", Err::Syntax, 4);
    // ---- limits: 16 nested brackets still work, absurd nesting is a polite syntax error
    val("((((((((((((((((1+1))))))))))))))))", 2);
    err("((((((((((((((((((((((((((((((((((((1", Err::Syntax);
    err("1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1", Err::Syntax);
    // ---- unknown variable text
    {
        Result r = evaluate("q+1", g_ctx);
        char b[64];
        error_text(r, b, sizeof b);
        report(strcmp(b, "q has no value yet") == 0, "text", "q+1", b);
        r = evaluate("1/0", g_ctx);
        error_text(r, b, sizeof b);
        report(strcmp(b, "Can't divide by zero") == 0, "text", "1/0", b);
    }
    // ---- formatting
    fmt(0, "0");
    fmt(1, "1");
    fmt(-1, "-1");
    fmt(0.375, "0.375");
    fmt(0.1 + 0.2, "0.3");
    fmt(1.0 / 3, "0.3333333333");
    fmt(2.0 / 3, "0.6666666667");
    fmt(3.14159265358979, "3.141592654");
    fmt(123456789.123, "123456789.1");
    fmt(9999999999.0, "9999999999");
    fmt(10000000000.0, "1e10");
    fmt(1.5e10, "1.5e10");
    fmt(123456789012.0, "1.23456789e11");
    fmt(-2.5e15, "-2.5e15");
    fmt(0.000001, "0.000001");
    fmt(0.0000001, "1e-7");
    fmt(0.00000123, "0.00000123");
    fmt(0.000000123, "1.23e-7");
    fmt(0.000123, "0.000123");
    fmt(9.9999999999, "10");
    fmt(0.99999999999, "1");
    fmt(1e300, "1e300");
    fmt(100, "100");
    fmt(-0.0, "0");
    fmt(1234567.891, "1234567.891");
    {
        Formatted f;
        format_number(6.0221e23, f);
        report(f.sci && f.exp == 23 && strcmp(f.mant, "6.0221") == 0, "format", "6.0221e23", f.mant);
        format_number(42, f);
        report(!f.sci && strcmp(f.mant, "42") == 0, "format", "42", f.mant);
    }
    // ---- fractions
    frac(0.375, true, 3, 8);
    frac(0.5, true, 1, 2);
    frac(1.0 / 3, true, 1, 3);
    frac(-0.75, true, -3, 4);
    frac(0.1 + 0.2, true, 3, 10);
    frac(2.5, true, 5, 2);
    frac(7.0 / 8, true, 7, 8);
    frac(1.0 / 1000, true, 1, 1000);
    frac(5, false);
    frac(3.14159265, false);
    frac(0.3333333, false);
    frac(1.0 / 1001, false);
    frac(1e12 + 0.5, false);
    {
        g_ctx.deg = true;
        Result r = evaluate("3/8", g_ctx);
        long n = 0, d = 0;
        report(to_fraction(r.value, &n, &d) && n == 3 && d == 8, "fraction", "3/8", "expression result");
    }
    // ---- exact storage round trip
    {
        double xs[] = {0.1, 1.0 / 3, 6.02214076e23, -2.5e-9, 123456.789};
        for (double x : xs) {
            char b[40];
            format_exact(x, b, sizeof b);
            report(strtod(b, nullptr) == x, "exact", b, "round trip");
        }
    }
    // ---- fuzzing: random strings must never crash and must give a consistent result
    {
        const char alphabet[] = "0123456789.+-*/^!%(),;=:[]{} abcdefghijklmnopqrstuvwxyz sincostanlogsqrtpiansE\t$#@\"'\\|~`<>?\x01\xC3\x97\xCF\x80\xFF";
        const int na = (int)sizeof(alphabet) - 1;
        int bad = 0;
        for (int it = 0; it < 200000; it++) {
            char s[400];
            int len = (int)(rnd() % 40);
            if (it % 5000 == 0) len = 300 + (int)(rnd() % 90);
            for (int i = 0; i < len; i++) s[i] = alphabet[rnd() % (unsigned)na];
            s[len] = 0;
            g_ctx.deg = (it & 1) != 0;
            Result r = evaluate(s, g_ctx);
            if (r.err == Err::None) {
                if (!(r.value == r.value) || isinf(r.value)) bad++;
            } else if (r.pos < 0 || r.pos > 400) {
                bad++;
            }
        }
        // nested / pathological shapes
        char big[600];
        memset(big, '(', 500); big[500] = 0;
        Result r = evaluate(big, g_ctx);
        report(r.err == Err::Syntax, "fuzz", "500 x (", "should be a syntax error");
        memset(big, '-', 250); big[250] = '1'; big[251] = 0;
        r = evaluate(big, g_ctx);
        report(r.err != Err::None || r.value == 1 || r.value == -1, "fuzz", "250 x -", "no crash");
        memset(big, 'x', 250); big[250] = 0;
        r = evaluate(big, g_ctx);
        report(true, "fuzz", "250 x x", "no crash");
        for (int i = 0; i < 100; i++) { big[2 * i] = '2'; big[2 * i + 1] = '^'; } big[200] = '2'; big[201] = 0;
        r = evaluate(big, g_ctx);
        report(r.err == Err::None || r.err == Err::TooBig || r.err == Err::Syntax, "fuzz", "2^2^...", "no crash");
        report(bad == 0, "fuzz", "200000 random strings", "inconsistent results");
        // random but well-formed numeric expressions never produce syntax errors
        int synt = 0;
        for (int it = 0; it < 20000; it++) {
            char s[120];
            int pos = 0;
            int terms = 1 + (int)(rnd() % 5);
            for (int k = 0; k < terms; k++) {
                if (k) s[pos++] = "+-*/"[rnd() % 4];
                pos += snprintf(s + pos, 20, "%u.%u", rnd() % 100, rnd() % 10);
            }
            s[pos] = 0;
            Result q = evaluate(s, g_ctx);
            if (q.err == Err::Syntax) synt++;
        }
        report(synt == 0, "fuzz", "well-formed expressions", "syntax error on valid input");
    }

    printf("calc engine tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
