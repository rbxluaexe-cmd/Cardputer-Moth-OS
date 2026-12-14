require("microbit"); mb.open("Image __add __get __list __loop __print accelerometer.get_z button_a.was_pressed button_b.is_pressed display.scroll display.set_pixel display.show len sleep"); local n, i, nums, z; __start(function() 

display.show(Image.HEART);
sleep(200);
n = 0
for __f1 = 0, (5) - 1 do i = __f1; __loop();
display.set_pixel(i, i, 9);
n = __add(n, i)
end nums = __list({[0] = 3, 1, 2}, 3)
nums:sort();
__print("sum", n, __get(nums, 0), len(nums));
sleep(1000);
display.scroll("Hi", 30);
z = accelerometer.get_z()
if ((z > 500) or (z < (-500))) then
__print("MB OK");
end while true do __loop();
if button_a.was_pressed() then
__print("button A");
display.show(Image.HAPPY);
end if button_b.is_pressed() then
display.show("B");
end sleep(50);
end end, true)
