// Force-included into jx_core/media.cpp by the simulator build: its fopen() reads the simulated card folder.
#pragma once
#include <stdio.h>
FILE *sim_fopen(const char *path, const char *mode);
#define fopen sim_fopen
