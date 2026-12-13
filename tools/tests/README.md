# jx_core host tests

Pure-logic tests (JRT ringtone parser, built-ins, alarm scheduling incl. DST in Europe/Rome).

    cmake -S tools/tests -B tools/tests/build -G "Visual Studio 17 2022"
    cmake --build tools/tests/build --config Release
    tools/tests/build/Release/jx_core_tests.exe

## JRT1 ringtone format
See the comment block at the top of `firmware/components/jx_core/jrt.h`. Example:

    JRT1 name="Dawn" tempo=112 wave=tri
    C5/8 E5/8 G5/4. r/8 C6/2

Header keys: name, tempo (30..300 quarter-notes/min), wave (sq|tri|sin|saw|pls), env (pluck|pad|bell|organ).
Notes: A-G [#|b] [octave 0-9] [/1|2|4|8|16|32] [.|..] [~]; `r` = rest; omitted octave/duration = previous;
`~` ties to the next note of equal pitch; `#` starts a comment line; `|` is ignored (bar lines).
