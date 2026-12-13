// sounds.h: every sound of the box: the notes of each tone, the phrase of each state, and what it plays while it starts.
// Pure logic (no Arduino). The tone calls, the voice explains, and only what needs a person insists: who is not looking
// has to tell "wait" (soft, low or single) from "act" (loud, in groups, again and again). When an alarm sounds is in announce.h.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "announce.h"

namespace chaka {

// Piece1..3: the planks of the start animation land. Wait: a link is still missing when that animation ends. Link1..3: the
// first, second and third link that arrives, whichever they are. Unsure: the answer of QNX is gone, or a link is.
enum class Sound : uint8_t { None = 0, Piece1, Piece2, Piece3, Wait, Link1, Link2, Link3, Auto, Stop, Driver, Unsure, TakeOver, Harder };
constexpr uint8_t kSoundCount = 14;

struct Note {
  uint16_t hz;  // 0 = silence
  uint16_t ms;
};

// soft: quieter, and each note fades from its first moment.
struct Tune {
  const Note* notes;
  uint8_t count;
  bool soft;
};

// The picture stands still while a note sounds. In a silence this long it moves again.
constexpr uint32_t kPaintGapMs = 100;

Tune tune_of(Sound s);
Sound sound_of(Announce a);  // when the state changes
Sound sound_of(Alarm a);     // each time the alarm is due

// How loud a note is at one of its samples, 0 to 1. It starts and ends at 0: a step would be a click.
float note_level(bool soft, uint32_t at, uint32_t samples, uint32_t rate);

enum class Phrase : uint8_t { None = 0, TakeOver, ConnectionLost, AutopilotOn, Stopped, YouAreDriving };
constexpr uint8_t kPhraseCount = 6;

Phrase phrase_of(Announce a);             // what the button of the box says
Phrase phrase_after(Alarm a, uint8_t i);  // what follows the first tone of an alarm by itself: i = 0, 1... until None

// Names for the serial port, and back. None when nothing has that name.
const char* sound_name(Sound s);
const char* phrase_name(Phrase p);
Sound sound_named(const char* name);
Phrase phrase_named(const char* name);

// What the start needs to know at each look.
struct StartView {
  int intro_frame = -1;  // the frame of the start animation on the screen. -1: it is over, or there is none
  bool can_up = false, wifi_up = false, qnx_up = false;
  bool alarm = false;    // an alarm sounds: nothing else does
};

// The sounds of the start, one at a time: the notes of the pieces, the link that arrives, and once the one for waiting. A
// link that comes back later is not an arrival.
class StartSounds {
 public:
  Sound next(const StartView& v, uint32_t now_ms);  // what to play now, or None

 private:
  Sound play(Sound s, uint32_t now_ms);
  uint8_t pieces_ = 0;                // notes of the animation already given
  int frame_ = -1;
  bool seen_[3] = {};                 // CAN, Wi-Fi, QNX
  uint8_t arrived_ = 0, links_ = 0;   // links that arrived, and how many of them had their note
  bool waited_ = false;
  bool sounded_ = false;
  uint32_t at_ms_ = 0;
};

}  // namespace chaka
