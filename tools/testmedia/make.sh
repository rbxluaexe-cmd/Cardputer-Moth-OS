#!/bin/bash
# Test media for the music player (lead). Run in WSL: bash make.sh  (needs lame + sox)
set -e
cd "$(dirname "$0")"
sox -n -r 44100 -c 2 -b 16 sweep.wav synth 60 sine 200-2000 gain -12
sox -n -r 32000 -c 1 -b 16 mono.wav synth 30 sine 440 gain -12
lame --quiet -b 128 --cbr --tt "CBR Sweep" --ta "JANUS Test" --tl "Lab Tones" --tn 1 sweep.wav t_cbr128.mp3
lame --quiet -V 4 --tt "VBR Sweep" --ta "JANUS Test" --tl "Lab Tones" --tn 2 --id3v2-only sweep.wav t_vbr.mp3
lame --quiet -b 64 -m m --tt "Mono Tone" --ta "JANUS Test" --id3v1-only mono.wav t_mono64.mp3
lame --quiet -b 128 --cbr -t --tt "No Header" sweep.wav t_noxing.mp3
sox -n -r 22050 -c 1 -b 16 t_tone.wav synth 12 sine 660 gain -12
head -c 20000 /dev/urandom > t_broken.mp3
ls -l *.mp3 *.wav
sox -n -r 48000 -c 2 -b 16 noise48.wav synth 40 pinknoise gain -18
lame --quiet -b 320 --cbr --resample 48 noise48.wav t_320_48k.mp3
lame --quiet -V 0 noise48.wav t_v0_48k.mp3
