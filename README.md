###  Vibin' and Codin'
# PSYTRIS
Absolutely unbemazing and maybe the greatest game on earth (totally original idea, not plagiarized from anywhere). 

I can't stop playing.
My hands are bleeding. MY HANDS ARE BLEEDING!!!!

-Prometheus

## Python GPU edition

Run `uv run python psytris.py` (or install requirements.txt). The plasma is evaluated by an OpenGL 3.3 shader in an offscreen framebuffer using the SDL window's own OpenGL context; existing Pygame effects are preserved by RGB readback and the completed canvas is presented as a GL texture. The renderer is printed at launch. Set `PSYTRIS_CPU_BACKGROUND=1` to compare with the original CPU plasma. The C++ edition retains its existing SDL plasma renderer; both editions use fixed piece colours.
