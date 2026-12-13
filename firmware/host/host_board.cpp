// host_board.cpp: runs the real main.cpp of a board on the computer, so a rehearsal can be tested with no hardware.
//   The serial port is stdin and stdout; closing stdin is pulling the plug. Each board is one process.
//   The CAN bus is a pair of loopback UDP ports ($CHAKA_CAN, "mine:other"), and so is the Wi-Fi of the car ($CHAKA_PHONES),
//   for tools/host/fake_remote.py. Screen, speaker, sensors and motors do nothing.
// It proves the logic of the firmware, its serial commands and its messages. It proves nothing about pins or timing.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "Arduino.h"
#include "Preferences.h"
#include "WiFiUdp.h"
#include "can_bus.h"
#ifdef HOST_GATEWAY
#include "screen_task.h"
#include "speaker.h"
#else
#include "motors.h"
#include "remote.h"
#include "sensors.h"
#endif

void setup();
void loop();

HostSerial Serial;
HostEsp ESP;
HostWiFi WiFi;

namespace {

int udp_socket(uint16_t port) {
  const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
  const int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0) return fd;
  perror("host_board: bind");
  close(fd);
  return -1;
}

std::string setting_path(const char* key) {
  const char* dir = getenv("CHAKA_NVS");
  return std::string(dir ? dir : ".") + "/" + key;
}

// "mine:other": a socket on this computer that only talks to the other port. Connected, so sending to nobody fails.
int udp_pair(const char* variable) {
  const char* ports = getenv(variable);
  int mine = 0, other = 0;
  if (!ports || sscanf(ports, "%d:%d", &mine, &other) != 2) return -1;
  const int fd = udp_socket(static_cast<uint16_t>(mine));
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(static_cast<uint16_t>(other));
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return fd >= 0 && connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0 ? fd : -1;
}

int can_fd = -1;
chaka::BusState bus = chaka::BusState::Stopped;

}  // namespace

uint32_t millis() {
  static timespec start{};
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  if (start.tv_sec == 0) start = t;
  return static_cast<uint32_t>((t.tv_sec - start.tv_sec) * 1000 + (t.tv_nsec - start.tv_nsec) / 1000000);
}

uint32_t micros() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<uint32_t>(t.tv_sec) * 1000000u + static_cast<uint32_t>(t.tv_nsec / 1000);
}

void delay(uint32_t ms) { usleep(ms * 1000); }

int HostSerial::available() {
  pollfd p{STDIN_FILENO, POLLIN, 0};
  return poll(&p, 1, 0) > 0;
}

int HostSerial::read() {
  char c;
  if (::read(STDIN_FILENO, &c, 1) != 1) exit(0);  // nobody at the other end: the board is off
  return c;
}

std::string IPAddress::toString() const {
  char s[INET_ADDRSTRLEN];
  in_addr a{value};
  return inet_ntop(AF_INET, &a, s, sizeof(s));
}

IPAddress HostWiFi::localIP() const { return {inet_addr("10.0.2.2")}; }

int WiFiUDP::begin(uint16_t port) {
  fd_ = udp_socket(port);
  return fd_ >= 0;
}

void WiFiUDP::stop() {
  close(fd_);
  fd_ = -1;
}

int WiFiUDP::parsePacket() {
  sockaddr_in a{};
  socklen_t alen = sizeof(a);
  const ssize_t n = recvfrom(fd_, in_, sizeof(in_), 0, reinterpret_cast<sockaddr*>(&a), &alen);
  if (n <= 0) return 0;
  in_len_ = static_cast<size_t>(n);
  from_.value = a.sin_addr.s_addr;
  from_port_ = ntohs(a.sin_port);
  return static_cast<int>(n);
}

int WiFiUDP::read(uint8_t* out, size_t size) {
  const size_t n = in_len_ < size ? in_len_ : size;
  memcpy(out, in_, n);
  return static_cast<int>(n);
}

size_t WiFiUDP::write(const uint8_t* data, size_t len) {
  if (len > sizeof(out_) - out_len_) return 0;
  memcpy(out_ + out_len_, data, len);
  out_len_ += len;
  return len;
}

int WiFiUDP::endPacket() {
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(to_port_);
  a.sin_addr.s_addr = to_.value;
  return sendto(fd_, out_, out_len_, 0, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == static_cast<ssize_t>(out_len_);
}

int Preferences::get(const char* key, int missing) {
  FILE* f = fopen(setting_path(key).c_str(), "r");
  if (!f) return missing;
  int v = missing;
  if (fscanf(f, "%d", &v) != 1) v = missing;
  fclose(f);
  return v;
}

void Preferences::put(const char* key, int v) {
  if (FILE* f = fopen(setting_path(key).c_str(), "w")) {
    fprintf(f, "%d\n", v);
    fclose(f);
  }
}

namespace canbus {

bool begin(Mode, int, int, unsigned long) {
  can_fd = udp_pair("CHAKA_CAN");
  if (can_fd < 0) return false;
  bus = chaka::BusState::Running;
  return true;
}

bool send(const chaka::CanFrame& f, uint32_t) { return ::send(can_fd, &f, sizeof(f), 0) == sizeof(f); }
bool receive(chaka::CanFrame& out, uint32_t) { return recv(can_fd, &out, sizeof(out), 0) == sizeof(out); }

Health health() {
  Health h;
  h.state = bus;
  return h;
}

void service() {}
const char* mode_name(Mode) { return "host"; }

}  // namespace canbus

#ifdef HOST_GATEWAY
namespace screen_task {
bool begin() { return true; }
void show(const ScreenModel&) {}
void set_rotation(int) {}
void set_invert(bool) {}
void set_swap_rb(bool) {}
void set_spi_mhz(int) {}
void set_drive(int) {}
void set_hold(bool) {}
void replay_intro() {}
int intro_frame() { return -1; }
Stats take_stats() { return {}; }
}  // namespace screen_task

namespace speaker {
void pins_low() {}
bool begin() { return true; }
void tone(chaka::Announce, bool) {}
void play(chaka::Sound, bool) {}
void say(chaka::Announce) {}
void speak(chaka::Phrase) {}
void set_muted(bool) {}
void set_tail(int) {}
void set_volume(int) {}
}  // namespace speaker
#else
namespace sensors {
bool begin() { return true; }
chaka::Distance laser(uint32_t) { return {}; }  // no sensors here: they do not answer
chaka::Distance ultrasonic(uint32_t) { return {}; }
}  // namespace sensors

namespace motors {
void begin() {}
void drive(const chaka::Turning&) {}
}  // namespace motors

// Each phone is a number in front of its text, and "closed" is one that left. No network, no password.
namespace remote {
namespace {
int fd = -1;
}
bool begin() {
  fd = udp_pair("CHAKA_PHONES");
  return fd >= 0;
}
void print_address() {}
bool receive(Message& out) {
  char in[64];
  const ssize_t n = fd < 0 ? -1 : recv(fd, in, sizeof(in) - 1, 0);
  if (n <= 0) return false;
  in[n] = 0;
  out = Message{};
  out.at_ms = millis();
  if (sscanf(in, "%d %31[^\n]", &out.who, out.text) != 2) out.text[0] = 0;
  out.closed = strcmp(out.text, "closed") == 0;
  return true;
}
void publish(const char* view, int driver) {
  char out[chaka::kViewSize + 16];
  const int n = snprintf(out, sizeof(out), "%d %s", driver, view);
  if (fd >= 0) (void)!send(fd, out, static_cast<size_t>(n), 0);
}
int phones() { return 0; }
}  // namespace remote
#endif

int main() {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  setup();
  for (;;) loop();
}
