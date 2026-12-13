// Calculator engine: tokenizer + recursive-descent parser that evaluates while parsing.
// Platform-free (no jx headers, no heap, no exceptions), unit-tested by tools/tests/calc_test.ps1.
//
// Grammar (lowest to highest precedence):
//   statement := [var '='] addsub ['=']
//   addsub    := muldiv { ('+'|'-') muldiv }
//   muldiv    := unary { ('*'|'/'|':') unary | implicit-multiplication power }
//   unary     := ('-'|'+') unary | power                  (-2^2 = -4)
//   power     := postfix [ '^' unary ]                    (right associative, 2^-3 ok)
//   postfix   := primary { '!' | '%' }                    (50% = 0.5)
//   primary   := number | pi | e | ans | variable | func '(' args ')' | func unary | '(' addsub ')'
// A missing ')' at the end of the input is closed automatically.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace calc {

enum class Err : uint8_t { None, Syntax, DivZero, Math, TooBig, UnknownVar };

constexpr int kMaxExprLen = 255;

struct Context {
    double vars[26];      // a..z (e is a constant, so vars[4] is never used)
    uint32_t set_mask;    // bit i set = variable i holds a value
    double ans;
    bool deg;             // true: trig functions work in degrees
    Context();
};

struct Result {
    Err err = Err::None;
    int pos = 0;          // index into the expression where the error is (caret position)
    double value = 0;
    int assign = -1;      // 0..25 when the statement was "x=..."; the caller stores the value
    char var = 0;         // the offending variable for Err::UnknownVar
};

// Evaluates one expression. Never crashes, whatever the input.
Result evaluate(const char *expr, const Context &ctx);

// "Syntax error", "Can't divide by zero", "Math error", "Too big", "x has no value yet".
void error_text(const Result &r, char *out, size_t cap);

// ---- number formatting ----
// Up to 10 significant digits, no trailing zeros, no digit grouping. |x| >= 1e10 or < 1e-6 use scientific form:
// mant "1.2345" and exp 12 (the UI draws mant x 10^exp).
struct Formatted {
    char mant[24];
    int exp;
    bool sci;
};
void format_number(double x, Formatted &out);
// Same digits as one string, "0.375" or "1.2345e12" (parseable by evaluate()).
void format_plain(double x, char *out, size_t cap);
// Full precision for storage ("%.17g").
void format_exact(double x, char *out, size_t cap);
// Simple fraction (denominator <= 1000, exact within 1e-12): true and num/den (den > 1) for non-integers.
bool to_fraction(double x, long *num, long *den);

}  // namespace calc
