require("microbit"); mb.open("__add __enumerate __floordiv __get __in __list __loop __mul __print __set __str __truthy abs float int len max min range round sleep str sum"); local bad, check, s, a, b, total, i, v, evens, k, r, d, n; __start(function() 



bad = __list({}, 0)

check = function(ok, what)
if (not __truthy(ok)) then
bad:append(what);


end end check(((((str(5) == "5") and (str(2.5) == "2.5")) and (str(true) == "True")) and (str(nil) == "None")), "str");
check(((((int("42") + 1) == 43) and (int((-2.7)) == (-2))) and (float("1.5") == 1.5)), "int/float");
check(((((__floordiv(7, 2) == 3) and (__floordiv((-7), 2) == (-4))) and ((7 % 3) == 1)) and (((-7) % 3) == 2)), "floordiv/mod");
check((((round(2.5) == 2) and (round(3.5) == 4)) and (round(1.234, 2) == 1.23)), "round");
check((((abs((-3)) == 3) and (min(4, 2, 8) == 2)) and (max(__list({[0] = 1, 9, 3}, 3)) == 9)), "abs/min/max");
check((((__add("ab", "cd") == "abcd") and (__mul("ab", 3) == "ababab")) and (len("hello") == 5)), "str ops");
check((__in("ell", "hello") and (not __in("z", "hello"))), "str in");
s = __add("x=", str(3))
check(((s == "x=3") and ((__str(s) .. "!") == "x=3!")), "f-string");

a = __list({[0] = 3, 1, 2}, 3)
a:append(5);
a:insert(0, 9);
check((str(a) == "[9, 3, 1, 2, 5]"), __add("list ", str(a)));
check((((a:pop() == 5) and (a:pop(0) == 9)) and (len(a) == 3)), "pop");
a:sort();
check((((a == a) and (__get(a, 0) == 1)) and (__get(a, (-1)) == 3)), "sort");
a:reverse();
check((((__get(a, 0) == 3) and (a:index(1) == 2)) and (a:count(2) == 1)), "reverse/index/count");
a:remove(2);
check((((len(a) == 2) and __in(3, a)) and (not __in(2, a))), "remove/in");
b = __add(a, __list({[0] = 7, 8}, 2))
check((((len(b) == 4) and (sum(b) == 19)) and (str(__list({[0] = "x", 1}, 2)) == "['x', 1]")), "list add/sum/str");
total = 0
for __f1, __g1 in __enumerate(b) do i = __f1; v = __g1; __loop();
total = __add(total, (i * v))
end check((total == __add(__add(__add((0 * 3), (1 * 1)), (2 * 7)), (3 * 8))), "enumerate");
evens = 0
for __f2 = 0, (10) - 1, 2 do k = __f2; __loop();
evens = __add(evens, k)
end check((evens == 20), "range step");
r = range(3)
check(((len(r) == 3) and (__get(r, 2) == 2)), "range list");

d = {["a"] = 1}
__set(d, "b", 2)
check((((__add(__get(d, "a"), __get(d, "b")) == 3) and __in("b", d)) and (len(d) == 2)), "dict");

n = 0
while true do __loop();
n = (n + 1)
if ((n % 2) == 0) then
do continue end
end if (n > 6) then
do break end
end end check((n == 7), "while");

if (len(bad) == 0) then
__print("MB API OK");

else __print("FAIL", bad);
end while true do __loop();
sleep(100);
end end, false)
