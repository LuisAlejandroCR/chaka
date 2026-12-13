// speaker.h: the gateway speaker (MAX98357A on I2S1): a short tone per announced state, the spoken state and the alarm.
// Playback runs in its own task, so CAN and UDP keep flowing while it sounds. Between sounds the I2S driver
// is removed and its pins are held low: floating, the amp turns the display SPI traffic into hiss. While it sounds that
// cure does not apply, so the picture of the box waits: see busy().
#pragma once

#include <atomic>

#include "announce.h"

namespace speaker {

// What has to sound again and again. It is a level and not a request: loop() leaves it here, and the playback task repeats
// the tone in its turn. A sound that the start or the end of the alarm made old is cut short.
inline std::atomic<chaka::Alarm> alarm{chaka::Alarm::Quiet};

void pins_low();         // also called first thing in setup(), before the display starts
bool begin();            // starts the playback task; false if it could not
void tone(chaka::Announce a, bool even_muted = false);  // the state's tone, queued
void say(chaka::Announce a);   // the state's phrase, queued; ignored while a phrase is queued or playing
void set_muted(bool on);       // mutes the automatic tones and the alarm (and drops queued ones); say() always speaks
bool muted();
void set_tail(int ms);         // silence after each sound, in ms
bool busy();             // from the moment a sound is taken until the pins are low again

}  // namespace speaker
