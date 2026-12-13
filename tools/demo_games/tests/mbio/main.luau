require("microbit"); mb.open("Image __add __list __loop __print __truthy accelerometer.get_z button_a.get_presses button_a.is_pressed display.clear display.get_pixel display.is_on display.scroll display.set_pixel display.show len music.BA_DING music.pitch music.play random.choice random.randint random.random random.seed running_time sleep str temperature"); local bad, check, x, img, small, start; __start(function() 





bad = __list({}, 0)

check = function(ok, what)
if (not __truthy(ok)) then
bad:append(what);


end end random.seed(5);
x = random.randint(1, 6)
check(((((1 <= x) and (x <= 6)) and ((0 <= random.random()) and (random.random() < 1))) and (random.choice(__list({[0] = 4}, 1)) == 4)), "random");

img = Image("90009:09090:00900:09090:90009")
check((((img:width() == 5) and (img:get_pixel(0, 0) == 9)) and (img:get_pixel(1, 0) == 0)), "Image");
img:set_pixel(1, 0, 5);
check(((img:get_pixel(1, 0) == 5) and (img:invert():get_pixel(0, 0) == 0)), "set_pixel/invert");
check(((img:shift_left(1):get_pixel(0, 0) == 5) and (Image.HEART:get_pixel(1, 0) == 9)), "shift/HEART");
small = Image(2, 2, __list({[0] = 1, 2, 3, 4}, 4))
check(((small:width() == 2) and (small:get_pixel(1, 1) == 4)), "Image(w,h,buf)");

display.clear();
display.set_pixel(2, 2, 7);
check(((display.get_pixel(2, 2) == 7) and display.is_on()), "display pixel");
display.show(Image.HAPPY);
check(((display.get_pixel(1, 1) == 9) and (display.get_pixel(0, 0) == 0)), "show image");
display.show("A");
display.show(__list({[0] = Image.YES, Image.NO}, 2), 50);
start = running_time()
display.scroll("Hi!", 20);
check(((running_time() - start) >= 200), __add("scroll waits ", str((running_time() - start))));
display.scroll("bg", 20, false);
check(((running_time() - start) < 2000), "scroll no wait");

start = running_time()
music.play(__list({[0] = "c4:1", "e", "g"}, 3));
check(((running_time() - start) >= 300), __add("music waits ", str((running_time() - start))));
music.play(music.BA_DING, false);
music.pitch(440, 50);
check((accelerometer.get_z() < (-500)), "accelerometer flat");
check(((not button_a.is_pressed()) and (button_a.get_presses() == 0)), "buttons");
check((temperature() > 0), "temperature");

if (len(bad) == 0) then
__print("MB IO OK");

else __print("FAIL", bad);
end while true do __loop();
sleep(100);
end end, true)
