// remote.cpp: the Wi-Fi access point of the car, its page (join_remote_page.py) on port 80 and its WebSocket on port 81.
// Two servers, so a phone that loads the page never delays the messages of the one that drives. Everything runs on core 0,
// and loop(), on core 1, only touches two queues without waiting. One task reads every socket, in turns: so there are few
// of them, each turn is short, and an order that waited for too long counts for nothing in the car (manual_drive.h).
#include "remote.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_http_server.h>
#include <esp_random.h>
#include <esp_rom_crc.h>
#include <lwip/sockets.h>

extern const uint8_t kPageStart[] asm("_binary__pio_remote_html_gz_start");
extern const uint8_t kPageEnd[] asm("_binary__pio_remote_html_gz_end");
#define PHOTO(name)                                                           \
  extern const uint8_t name##_start[] asm("_binary__pio_" #name "_webp_start"); \
  extern const uint8_t name##_end[] asm("_binary__pio_" #name "_webp_end")
PHOTO(wheel);
PHOTO(brake);
PHOTO(accelerator);
PHOTO(lever);
#undef PHOTO

namespace remote {
namespace {

constexpr char kNetwork[] = "chaka-remote";
constexpr int kChannel = 6;
constexpr int kJoinedMax = 4;        // on the Wi-Fi: one that left without a word keeps its place for minutes
constexpr int kPhonesMax = 2;        // with a socket: the one that drives and one that watches
constexpr suseconds_t kTurnUs = 30000;  // what a phone that stops halfway can make the others wait, at each read
constexpr int kCore = 0;

// A photo of the control. The phone keeps it, and asks if it changed each time it loads the page: a new firmware may have others.
struct Photo {
  const char* path;
  const uint8_t* start;
  const uint8_t* end;
};
const Photo kPhotos[] = {{"/assets/remote/wheel.webp", wheel_start, wheel_end},
                         {"/assets/remote/brake.webp", brake_start, brake_end},
                         {"/assets/remote/accelerator.webp", accelerator_start, accelerator_end},
                         {"/assets/remote/lever.webp", lever_start, lever_end}};

struct View {
  int driver;
  char text[chaka::kViewSize];
};

char password[chaka::kPasswordSize];
QueueHandle_t inbox = nullptr;   // Message, from the phones to loop()
QueueHandle_t outbox = nullptr;  // View, from loop() to the phones: only the latest one
httpd_handle_t page_server = nullptr, socket_server = nullptr;
View sent;                       // written only while sending is false
volatile bool sending = false;
volatile int connected = 0;
struct Guest {
  int fd = -1;
  chaka::Talk talk;
};
Guest guests[kPhonesMax];        // only in the task of the socket server

// Made once, in this board, with its radio on, which is what makes esp_random() truly random. It is never in the code.
void load_password() {
  Preferences settings;
  settings.begin("remote", false);
  if (settings.getString("pass", password, sizeof(password)) != sizeof(password)) {
    chaka::make_password(password, esp_random);
    settings.putString("pass", password);
  }
  settings.end();
}

esp_err_t on_page(httpd_req_t* req) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");  // after loading a new firmware the old page must not stay
  return httpd_resp_send(req, reinterpret_cast<const char*>(kPageStart), kPageEnd - kPageStart);
}

esp_err_t on_photo(httpd_req_t* req) {
  const Photo& photo = *static_cast<const Photo*>(req->user_ctx);
  const size_t size = photo.end - photo.start;
  if (size == 0) return httpd_resp_send_404(req);
  char tag[16], known[32];
  snprintf(tag, sizeof(tag), "\"%08lx\"", static_cast<unsigned long>(esp_rom_crc32_le(0, photo.start, size)));
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(req, "ETag", tag);
  if (httpd_req_get_hdr_value_str(req, "If-None-Match", known, sizeof(known)) == ESP_OK && strstr(known, tag)) {
    httpd_resp_set_status(req, "304 Not Modified");
    return httpd_resp_send(req, nullptr, 0);
  }
  httpd_resp_set_type(req, "image/webp");
  return httpd_resp_send(req, reinterpret_cast<const char*>(photo.start), size);
}

// Any page in that phone can try to open a socket here, and its browser says which one it is.
bool from_own_page(httpd_req_t* req) {
  char origin[40];
  return httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) == ESP_OK &&
         chaka::is_own_page(origin, WiFi.softAPIP().toString().c_str());
}

bool talks_too_much(int fd) {
  for (Guest& g : guests)
    if (g.fd == fd) return !g.talk.takes_one(millis());
  return true;
}

// Any failure closes that phone, and a closed phone stops the car.
esp_err_t on_socket(httpd_req_t* req) {
  if (req->method == HTTP_GET) return from_own_page(req) ? ESP_OK : ESP_FAIL;  // it has just connected
  if (talks_too_much(httpd_req_to_sockfd(req))) return ESP_FAIL;
  httpd_ws_frame_t frame = {};
  Message m;
  if (httpd_ws_recv_frame(req, &frame, 0) != ESP_OK) return ESP_FAIL;
  if (frame.type != HTTPD_WS_TYPE_TEXT || frame.len > chaka::kPhoneTextMax) return ESP_FAIL;
  frame.payload = reinterpret_cast<uint8_t*>(m.text);
  if (frame.len != 0 && httpd_ws_recv_frame(req, &frame, chaka::kPhoneTextMax) != ESP_OK) return ESP_FAIL;
  m.text[frame.len] = 0;
  m.who = httpd_req_to_sockfd(req);
  xQueueSend(inbox, &m, 0);
  return ESP_OK;
}

esp_err_t on_open(httpd_handle_t, int fd) {
  const int yes = 1, quiet_s = 3, every_s = 1, times = 3;  // a phone that went away without a word is closed after 6 s
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
  setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &yes, sizeof(yes));
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &quiet_s, sizeof(quiet_s));
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &every_s, sizeof(every_s));
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &times, sizeof(times));
  const timeval turn = {0, kTurnUs};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &turn, sizeof(turn));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &turn, sizeof(turn));
  for (Guest& g : guests)
    if (g.fd < 0) {
      g = Guest();
      g.fd = fd;
      break;
    }
  connected = connected + 1;
  return ESP_OK;
}

void on_close(httpd_handle_t, int fd) {
  Message m;
  m.who = fd;
  m.closed = true;
  xQueueSend(inbox, &m, pdMS_TO_TICKS(10));
  for (Guest& g : guests)
    if (g.fd == fd) g.fd = -1;
  connected = connected - 1;
  close(fd);
}

bool takes_more(int fd) {
  pollfd p = {fd, POLLOUT, 0};
  return poll(&p, 1, 0) == 1 && (p.revents & POLLOUT);
}

// In the task of the socket server. A phone that went away without a word fills its buffer: it misses this one, so it
// never delays the messages of the others, and the keep-alive of TCP closes it.
void send_view(void*) {
  char text[chaka::kViewSize + 1];
  int fds[kPhonesMax];
  size_t n = kPhonesMax;
  if (httpd_get_client_list(socket_server, &n, fds) == ESP_OK) {
    for (size_t i = 0; i < n; ++i) {
      if (httpd_ws_get_fd_info(socket_server, fds[i]) != HTTPD_WS_CLIENT_WEBSOCKET || !takes_more(fds[i])) continue;
      const int len = snprintf(text, sizeof(text), "%c%s", fds[i] == sent.driver ? '1' : '0', sent.text);
      httpd_ws_frame_t frame = {};
      frame.final = true;
      frame.type = HTTPD_WS_TYPE_TEXT;
      frame.payload = reinterpret_cast<uint8_t*>(text);
      frame.len = static_cast<size_t>(len);
      httpd_ws_send_frame_async(socket_server, fds[i], &frame);
    }
  }
  sending = false;
}

// Asking the server to send can wait for the network, so loop() does not do it: this task does.
void courier(void*) {
  View v;
  for (;;) {
    xQueueReceive(outbox, &v, portMAX_DELAY);
    if (sending) continue;  // the one before is still on its way: the next one is newer anyway
    sent = v;
    sending = true;
    if (httpd_queue_work(socket_server, send_view, nullptr) != ESP_OK) sending = false;
  }
}

httpd_config_t server_config(uint16_t port, uint16_t control_port) {
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.server_port = port;
  c.ctrl_port = control_port;
  c.core_id = kCore;
  c.lru_purge_enable = true;
  c.recv_wait_timeout = c.send_wait_timeout = 1;  // seconds
  return c;
}

bool start_servers() {
  httpd_config_t pages = server_config(80, 32768);
  pages.max_open_sockets = 3;
  pages.task_priority = 2;
  if (httpd_start(&page_server, &pages) != ESP_OK) return false;
  httpd_uri_t page = {};
  page.uri = "/";
  page.method = HTTP_GET;
  page.handler = on_page;
  if (httpd_register_uri_handler(page_server, &page) != ESP_OK) return false;
  for (const Photo& photo : kPhotos) {
    page.uri = photo.path;
    page.handler = on_photo;
    page.user_ctx = const_cast<Photo*>(&photo);
    if (httpd_register_uri_handler(page_server, &page) != ESP_OK) return false;
  }

  httpd_config_t sockets = server_config(81, 32769);
  sockets.max_open_sockets = kPhonesMax;
  sockets.open_fn = on_open;
  sockets.close_fn = on_close;
  if (httpd_start(&socket_server, &sockets) != ESP_OK) return false;
  httpd_uri_t socket = {};
  socket.uri = "/ws";
  socket.method = HTTP_GET;
  socket.handler = on_socket;
  socket.is_websocket = true;
  return httpd_register_uri_handler(socket_server, &socket) == ESP_OK;
}

}  // namespace

bool begin() {
  inbox = xQueueCreate(32, sizeof(Message));
  outbox = xQueueCreate(1, sizeof(View));
  if (!inbox || !outbox) return false;
  WiFi.persistent(false);  // the password lives in one place only
  if (!WiFi.mode(WIFI_AP)) return false;
  load_password();
  if (!WiFi.softAP(kNetwork, password, kChannel, 0, kJoinedMax) || !start_servers()) return false;
  return xTaskCreatePinnedToCore(courier, "remote", 3072, nullptr, 2, nullptr, kCore) == pdPASS;
}

void print_address() {
  Serial.printf("remote: join the Wi-Fi \"%s\", password %s, and open http://%s\n", kNetwork, password,
                WiFi.softAPIP().toString().c_str());
}

bool receive(Message& out) { return inbox && xQueueReceive(inbox, &out, 0) == pdTRUE; }

void publish(const char* view, int driver) {
  if (!outbox || connected == 0) return;
  View v;
  v.driver = driver;
  strlcpy(v.text, view, sizeof(v.text));
  xQueueOverwrite(outbox, &v);
}

int phones() { return connected; }

}  // namespace remote
