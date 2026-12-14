// clip_player.h: which frame of which clip the car screen shows next, and the words over it.
// Pure logic (no Arduino). It only follows the decision of QNX: the words change at once, the picture changes at the
// next frame where the running clip can be left without a jump. A change with no clip of its own goes through a short
// blackout. TAKE OVER plays the road of AUTO in amber under its countdown, because the car goes on driving.
// The person starts at the wheel: DRIVER, waiting for QNX. Once QNX has decided, losing its answer is UNSURE.
// The link icons keep one rule: steady is connected; blinking (CAN, QNX) or filling up (Wi-Fi) is waiting or down. The
// intro plays with the name of the project alone, no icons and no state, until its last frame or the first decision.
#pragma once

#include <stdint.h>

#include "clip_pack.h"
#include "takeover_frames.h"

namespace chaka {

// What the screen is about. Home: the person drives, because QNX says so or because it has not decided yet. Unsure: QNX was
// deciding and its answer is gone; the car stops (fail closed).
enum class Scene : uint8_t { Home, Auto, Stop, Unsure };

enum class Caption : uint8_t {
  None, YouAreDriving, SensorsDisagree, CarSilent, SensorMissing, PilotSilent, LowConfidence, PathClear, ObstacleAhead, GuardSilent,
  WaitCan, WaitWifi, WaitQnx, NoWifi, QnxLost, NobodyTook
};

struct ClipInput {
  bool can_up = false, wifi_up = false, qnx_up = false;
  Scene scene = Scene::Unsure;
  bool warning = false;  // the person drives because something failed, not because they asked
  bool take_over = false;  // the autopilot still drives and asks the person to take the car
  uint8_t seconds = 0;     // how long it goes on asking, as QNX says it. 0: it is not asking
  bool raised = false;     // nobody answered for a while: it asks harder
  bool flash = false;      // the strong half of the pulse, see Pulse
  Caption caption = Caption::GuardSilent;
  bool ends_intro = false;  // QNX has decided, or an alarm sounds: the start animation covers neither
};

// The scene and the cause of a decision, only while the link and the decision are fresh.
void read_decision(bool qnx_alive, bool decision_fresh, const TakeoverDecision& d, ClipInput& out);

// While the person drives, a sensor that the car says does not answer is the cause, for as long as it lasts (row 10 of
// manual_drive.h): it drives at speed 1 because of it.
void note_sensors(ClipInput& in, bool car_alive, uint8_t car_flags);

// Without a decision, the cause is the link that is missing: one still awaited until QNX decides for the first time, one
// that was lost after that.
void name_cause(ClipInput& in, bool decided_ever);

// How much light is left of the picture behind TAKE OVER: the car still drives, but the words and the number come first.
constexpr uint8_t kWarnLight = 110, kFlashLight = 185;  // the second one in the strong half of the pulse
constexpr uint8_t kIconDim = 77;    // 30 %: the low half of a blink can still be read in a photo
constexpr uint8_t kWifiPieces = 4;  // the dot and three arcs

struct Shot {
  ClipId clip = ClipId::Intro;
  uint16_t frame = 0;
  uint8_t light = 255;           // 0: black, nothing to decode
  bool word = false;             // the scene's word is shown over the caption
  bool take_over = false;        // and that word is TAKE OVER, whatever the caption
  uint8_t seconds = 0;           // the countdown: the number, and one piece of the ring for each. 0: no countdown
  bool raised = false;           // the warning asks harder
  bool flash = false;            // the countdown and the picture are in the strong half of its pulse
  bool amber = false;            // the green of the clip is painted amber
  Caption caption = Caption::None;
  uint8_t wordmark = 0;          // opacity of the name during the intro
  uint8_t can = 0, qnx = 0;      // opacity of these two icons. 0: no icon
  uint8_t wifi = 0;              // lit pieces of the Wi-Fi icon, from the dot up; the others are dim. 0: no icon
  bool operator==(const Shot& o) const {
    return clip == o.clip && frame == o.frame && light == o.light && word == o.word && take_over == o.take_over && seconds == o.seconds && raised == o.raised && flash == o.flash &&
           amber == o.amber && caption == o.caption && wordmark == o.wordmark && can == o.can && qnx == o.qnx && wifi == o.wifi;
  }
};

// The pulse of a warning that asks harder: once per second, half of it strong. A sound holds the picture, so the end of each
// one restarts the pulse at its weak half: the strong one comes back just before the next sound, and stays while it plays.
class Pulse {
 public:
  void restart() { at_ = 0; }
  bool next(bool raised, uint8_t fps);  // one call per frame period: true in the strong half. It starts strong

 private:
  bool on_ = false;
  uint8_t at_ = 0;
};

// The screen of a box with no clips to play: black, with the word, its cause and the countdown. No icons, the cause names the link.
Shot text_shot(const ClipInput& in);

// While the speaker sounds the picture may wait, because the amplifier picks up the display bus. New words never do: the
// screen must not keep saying AUTO over a STOP. Nor does a warning that gets harder: its first strong frame goes with its
// first tone. The number of the countdown does wait: a sound is shorter than its second.
bool may_wait(const Shot& shown, const ClipInput& now);

// Whether the clips are still worth reading. One bad read passes: the words cover that frame and the clip goes on. With
// kBadReadsToStop in a row the flash is gone, and the words stay until the next reset. A fade reads one frame several
// times: those count as one.
constexpr uint8_t kBadReadsToStop = 3;

class ClipHealth {
 public:
  bool good() const { return bad_ < kBadReadsToStop; }
  void painted(const Shot& s, bool ok);  // after each shot; a black one reads nothing, so it says nothing

 private:
  uint8_t bad_ = 0;
  ClipId clip_ = ClipId::Intro;  // the last bad frame
  uint16_t frame_ = 0;
};

class ClipPlayer {
 public:
  explicit ClipPlayer(const ClipPack& pack) : pack_(pack) {}
  void restart();                   // plays the intro again
  void skip_intro();                // straight to the scene of the next input
  Shot next(const ClipInput& in);   // one call per frame period (1 / pack fps)

 private:
  void step(const ClipInput& in);
  void put_icons(const ClipInput& in, Shot& s);
  void go(const ClipInput& in, bool may_leave);
  void play(ClipId c) { clip_ = c, frame_ = 0; }
  const ClipPack& pack_;
  ClipId clip_ = ClipId::Intro;
  uint16_t frame_ = 0;
  uint8_t dark_ = 0;                // blackout steps left
  bool amber_ = false;              // from TAKE OVER until the picture leaves that road: it never turns green again on its way to DRIVER
  uint32_t beat_ = 0;               // frame periods since power-on: the clock of the icons, whatever clip is on
  bool started_ = false;
};

}  // namespace chaka
