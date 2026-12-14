# Simulator fixture (tools/sim/scripts/game_mbapi.txt): the Python subset of the micro:bit converter, checked one by
# one. Prints "MB API OK" or the failures.
from microbit import *

bad = []

def check(ok, what):
    if not ok:
        bad.append(what)

# numbers and strings
check(str(5) == "5" and str(2.5) == "2.5" and str(True) == "True" and str(None) == "None", "str")
check(int("42") + 1 == 43 and int(-2.7) == -2 and float("1.5") == 1.5, "int/float")
check(7 // 2 == 3 and -7 // 2 == -4 and 7 % 3 == 1 and -7 % 3 == 2, "floordiv/mod")
check(round(2.5) == 2 and round(3.5) == 4 and round(1.234, 2) == 1.23, "round")
check(abs(-3) == 3 and min(4, 2, 8) == 2 and max([1, 9, 3]) == 9, "abs/min/max")
check("ab" + "cd" == "abcd" and "ab" * 3 == "ababab" and len("hello") == 5, "str ops")
check("ell" in "hello" and not ("z" in "hello"), "str in")
s = "x=" + str(3)
check(s == "x=3" and f"{s}!" == "x=3!", "f-string")
# lists
a = [3, 1, 2]
a.append(5)
a.insert(0, 9)
check(str(a) == "[9, 3, 1, 2, 5]", "list " + str(a))
check(a.pop() == 5 and a.pop(0) == 9 and len(a) == 3, "pop")
a.sort()
check(a == a and a[0] == 1 and a[-1] == 3, "sort")
a.reverse()
check(a[0] == 3 and a.index(1) == 2 and a.count(2) == 1, "reverse/index/count")
a.remove(2)
check(len(a) == 2 and 3 in a and not (2 in a), "remove/in")
b = a + [7, 8]
check(len(b) == 4 and sum(b) == 19 and str(["x", 1]) == "['x', 1]", "list add/sum/str")
total = 0
for i, v in enumerate(b):
    total += i * v
check(total == 0 * 3 + 1 * 1 + 2 * 7 + 3 * 8, "enumerate")
evens = 0
for k in range(0, 10, 2):
    evens += k
check(evens == 20, "range step")
r = range(3)
check(len(r) == 3 and r[2] == 2, "range list")
# dicts
d = {"a": 1}
d["b"] = 2
check(d["a"] + d["b"] == 3 and "b" in d and len(d) == 2, "dict")
# while / break / continue
n = 0
while True:
    n += 1
    if n % 2 == 0:
        continue
    if n > 6:
        break
check(n == 7, "while")

if len(bad) == 0:
    print("MB API OK")
else:
    print("FAIL", bad)
while True:
    sleep(100)
