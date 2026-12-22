#!/bin/sh
make
sh png2pnm.sh
sh pnm2png.sh

sh test_pnm2png_overflow.sh
