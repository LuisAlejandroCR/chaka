// clip_player.h: which frame of which clip the car screen shows next, and the words over it.
// Pure logic (no Arduino). It only follows the decision of QNX: the words change at once, the picture changes at the
// next frame where the running clip can be left without a jump. A change with no clip of its own goes through a short
// blackout. The intro never stops for a link: it names the one still missing and, if QNX has not spoken, ends in UNSURE.
// The link icons keep one rule: steady is connected; blinking (CAN, QNX) or filling up (Wi-Fi) is waiting or down.
#pragma once

#include <stdint.h>

#include "clip_pack.h"
#include "takeover_frames.h"

namespace chaka {

// What the screen is about. Unsure: no fresh decision from QNX (fail closed).
enum class Scene : uint8_t { Home, Auto, Stop, Unsure };

enum class Caption : uint8_t {
  None, YouAreDriving, SensorsDisagree, CarSilent, SensorMissing, PilotSilent, LowConfidence, PathClear, ObstacleAhead, GuardSilent,
  WaitCan, WaitWifi, WaitQnx
};

struct ClipInput {
  bool can_up = false, wifi_up = false, qnx_up = false;
  Scene scene = Scene::Unsure;
  bool warning = false;  // the guard took the wheel because something failed, not because the driver asked
  Caption caption = Caption::GuardSilent;
};

// The scene and the cause of a decision, only while the link and the decision are fresh.
void read_decision(bool qnx_alive, bool decision_fresh, const TakeoverDecision& d, ClipInput& out);

// Until QNX is heard for the first time there is no guard to call silent: UNSURE names the link still missing.
void name_wait(ClipInput& in);

constexpr uint8_t kIconDim = 77;    // 30 %: the low half of a blink can still be read in a photo
constexpr uint8_t kWifiPieces = 4;  // the dot and three arcs

struct Shot {
  ClipId clip = ClipId::Intro;
  uint16_t frame = 0;
  uint8_t light = 255;           // 0: black, nothing to decode
  bool word = false;             // the scene's word is shown over the caption
  Caption caption = Caption::None;
  uint8_t wordmark = 0;          // opacity of the name during the intro
  uint8_t can = 0, qnx = 0;      // opacity of these two icons
  uint8_t wifi = 0;              // lit pieces of the Wi-Fi icon, from the dot up; the others are dim. 0: no icon
  bool operator==(const Shot& o) const {
    return clip == o.clip && frame == o.frame && light == o.light && word == o.word && caption == o.caption && wordmark == o.wordmark &&
           can == o.can && qnx == o.qnx && wifi == o.wifi;
  }
};

// While the speaker sounds the picture may wait, because the amplifier picks up the display bus. New words never do: the
// screen must not keep saying AUTO over a STOP.
bool may_wait(const Shot& shown, const ClipInput& now);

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
  uint32_t beat_ = 0;               // frame periods since power-on: the clock of the icons, whatever clip is on
  bool started_ = false;
};

}  // namespace chaka
