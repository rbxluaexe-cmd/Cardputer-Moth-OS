# Simulator fixture (tools/sim/scripts/game_mbio.txt): display, images, music, random and the sensors, checked one by
# one. Prints "MB IO OK" or the failures.
from microbit import *
import random
import music

bad = []

def check(ok, what):
    if not ok:
        bad.append(what)

# random
random.seed(5)
x = random.randint(1, 6)
check(1 <= x <= 6 and 0 <= random.random() < 1 and random.choice([4]) == 4, "random")
# images
img = Image("90009:09090:00900:09090:90009")
check(img.width() == 5 and img.get_pixel(0, 0) == 9 and img.get_pixel(1, 0) == 0, "Image")
img.set_pixel(1, 0, 5)
check(img.get_pixel(1, 0) == 5 and img.invert().get_pixel(0, 0) == 0, "set_pixel/invert")
check(img.shift_left(1).get_pixel(0, 0) == 5 and Image.HEART.get_pixel(1, 0) == 9, "shift/HEART")
small = Image(2, 2, [1, 2, 3, 4])
check(small.width() == 2 and small.get_pixel(1, 1) == 4, "Image(w,h,buf)")
# display
display.clear()
display.set_pixel(2, 2, 7)
check(display.get_pixel(2, 2) == 7 and display.is_on(), "display pixel")
display.show(Image.HAPPY)
check(display.get_pixel(1, 1) == 9 and display.get_pixel(0, 0) == 0, "show image")
display.show("A")
display.show([Image.YES, Image.NO], delay=50)
start = running_time()
display.scroll("Hi!", delay=20)
check(running_time() - start >= 200, "scroll waits " + str(running_time() - start))
display.scroll("bg", delay=20, wait=False)
check(running_time() - start < 2000, "scroll no wait")
# music
start = running_time()
music.play(["c4:1", "e", "g"])
check(running_time() - start >= 300, "music waits " + str(running_time() - start))
music.play(music.BA_DING, wait=False)
music.pitch(440, 50)
check(accelerometer.get_z() < -500, "accelerometer flat")
check(not button_a.is_pressed() and button_a.get_presses() == 0, "buttons")
check(temperature() > 0, "temperature")

if len(bad) == 0:
    print("MB IO OK")
else:
    print("FAIL", bad)
while True:
    sleep(100)
