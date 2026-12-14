// speaker.h: the gateway speaker (MAX98357A on I2S1): the tones of the box, the spoken state and the alarm with its phrases.
// Playback runs in its own task, so CAN and UDP keep flowing while it sounds. Between sounds the I2S driver
// is removed and its pins are held low: floating, the amp turns the display SPI traffic into hiss. While it sounds that
// cure does not apply, so the picture of the box waits: see busy(). Which notes and which phrase, in sounds.h.
#pragma once

#include <atomic>

#include "announce.h"
#include "sounds.h"

namespace speaker {

// What has to sound again and again. It is a level and not a request: loop() leaves it here, and the playback task repeats
// the tone in its turn, with its phrase after the first one. A sound that the start or the end of the alarm made old is cut short.
inline std::atomic<chaka::Alarm> alarm{chaka::Alarm::Quiet};
// What the screen says now, left here the same way: a tone or a phrase that names another state is cut short.
inline std::atomic<chaka::Announce> state{chaka::Announce::Driver};

void pins_low();         // also called first thing in setup(), before the display starts
bool begin();            // starts the playback task; false if it could not
void tone(chaka::Announce a, bool even_muted = false);  // the state's tone, queued
void play(chaka::Sound s, bool even_muted = false);     // any tone, queued
void say(chaka::Announce a);   // the state's phrase, queued; ignored while a phrase is queued or playing
void speak(chaka::Phrase p);   // any phrase, whatever the state: to hear it from the serial port
void set_muted(bool on);       // mutes the automatic sounds and the alarm (and drops queued ones); say() always speaks
bool muted();
void set_tail(int ms);         // silence after each sound that is not soft, in ms
void set_volume(int percent);  // 0 plays silence in the same time, to measure the picture in a quiet room
bool busy();             // from the moment a sound is taken until the pins are low again
bool talks();            // after a tone that a phrase follows, until the next tone: what sounds is not over yet

}  // namespace speaker
