// Small animated Grok Bot face for the CYD (320x240 ILI9341), used on the Grok page and in the on-screen keyboard header.
//
// Credit: the motion style (spring-driven morphs, squash & stretch, loading dots, comet trail, notification dot)
// is inspired by Benji Taylor's animation work:
//   https://github.com/benjitaylor
//   https://x.com/benjitaylor/status/2093784094060736634
//   https://benji.org
// No code from him is used (none is public); this is an independent implementation of that style, ported
// from the Desk Buddy's anim.h / face.cpp (blue ball, cut-out pill eyes, 3D head turn).
#pragma once
#include <stdint.h>
#include <stddef.h>

enum GfMode : uint8_t {
  GF_IDLE,       // blink, glances, head turns, occasional behaviours (comet, hops, ...)
  GF_TYPE,       // user is typing: faces the user, glances at the text, small hop per key
  GF_LISTEN,     // question sent: facing the user, wide eyes, halo
  GF_THINK,      // waiting for the reply: shrinks to three loading dots
  GF_REPLY,      // reply arrived: perk up (happy ^ ^), notification dot, talking bounce for ~3 s
  GF_ERROR,      // error: sad, dimmed
  GF_CONFUSED    // timeout: confused eyes
};

// Allocates the strip buffer (size x ceil(size/4) RGB565) and the animation state. Safe to call again with another size.
// follow = true: the mode follows GROK.state (Grok page). false: the caller sets the mode (keyboard).
bool gfBegin(int size, int x, int y, bool follow);
void gfEnd();                       // frees everything
bool gfActive();
void gfSetMode(GfMode m);
void gfTick();                      // animate + draw if a frame is due (about 25 fps); cheap otherwise
void gfRedraw();                    // draw the current frame now (after a modal repaint)
void gfTyped();                     // a key was pressed
void gfPoke();                      // tapped: trigger a random behaviour
size_t gfBytes();                   // heap in use while active
