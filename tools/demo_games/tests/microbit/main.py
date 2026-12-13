# Simulator fixture (tools/sim/scripts/game_microbit.txt): a micro:bit program converted by pc/src/convert/microbit.ts.
from microbit import *
display.show(Image.HEART)
sleep(200)
n = 0
for i in range(5):
    display.set_pixel(i, i, 9)
    n += i
nums = [3, 1, 2]
nums.sort()
print("sum", n, nums[0], len(nums))
sleep(1000)
display.scroll("Hi", delay=30)
z = accelerometer.get_z()
if z > 500 or z < -500:
    print("MB OK")
while True:
    if button_a.was_pressed():
        print("button A")
        display.show(Image.HAPPY)
    if button_b.is_pressed():
        display.show("B")
    sleep(50)
