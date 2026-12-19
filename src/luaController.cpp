#include "luaController.h"
#include "luaEffect.h"
#include "spatialMap.h"
#include "webSockets.h"
#include <atomic>
#include <mutex>
#include <memory>

namespace LuaEffects {
namespace {
constexpr int filenameSize = 49;
struct Session {
  uint32_t generation = 0;
  char file[filenameSize]{};
  char error[160]{};
  bool loading = false;
  bool active = false;
  Description description{};
  int values[maxControls]{};
  uint32_t renderUs = 0;
  size_t memory = 0;
};
Session session;
std::mutex mutex;
using Guard = std::lock_guard<std::mutex>;
std::atomic<bool> listening{false};
std::atomic<bool> requested{false};

bool validFilename(const String& s) {
  if (s.length() < 5 || s.length() >= filenameSize || !s.endsWith(".lua")) return false;
  for (unsigned i = 0; i < s.length()-4; ++i) {
    char c = s[i];
    if (!isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') return false;
  }
  return true;
}

void reset() {
  ++session.generation;
  session.active = session.loading = false;
  session.file[0] = session.error[0] = 0;
  listening = requested = false;
}

bool loadFile(Effect& effect, const char* file, const char*& error) {
  error = "Cannot read script. Check file size and free memory.";
  File input = LittleFS.open(String("/") + file, "r");
  size_t bytes = input ? input.size() : 0;
  if (!bytes || bytes > maxSource) return false;
  std::unique_ptr<char[]> source(new (std::nothrow) char[bytes]);
  if (!source || input.readBytes(source.get(), bytes) != bytes) return false;
  error = nullptr;
  return effect.load(source.get(), bytes, NUM_LEDS);
}

void sendJson(AsyncWebServerRequest* req, JsonDocument& doc) {
  auto* response = req->beginResponseStream("application/json");
  response->addHeader("Cache-Control", "no-store");
  serializeJson(doc, *response);
  req->send(response);
}

void state(AsyncWebServerRequest* req) {
  // AsyncTCP callbacks run serially. Keep the large snapshot off its stack
  // and release the lock before allocating JSON or waiting on the network.
  static Session view;
  {
    Guard lock(mutex);
    view = session;
  }
  JsonDocument doc;
  doc["generation"] = view.generation;
  doc["file"] = view.file;
  doc["error"] = view.error;
  doc["loading"] = view.loading;
  doc["active"] = view.active;
  if (view.active) {
    doc["name"] = view.description.name;
    doc["audio"] = view.description.audio;
    doc["needsMap"] = view.description.needsMap;
    doc["renderUs"] = view.renderUs;
    doc["memory"] = view.memory;
    auto controls = doc["controls"].to<JsonArray>();
    for (int i = 0; i < view.description.count; ++i) {
      const auto& c = view.description.controls[i];
      auto out = controls.add<JsonObject>();
      out["key"] = c.key;
      out["label"] = c.label;
      out["hint"] = c.hint;
      out["type"] = c.kind == Kind::Color ? "color" : c.kind == Kind::Toggle ? "toggle" : "slider";
      out["min"] = c.low;
      out["max"] = c.high;
      out["step"] = c.step;
      out["value"] = view.values[i];
    }
  }
  sendJson(req, doc);
}

bool sameOrigin(AsyncWebServerRequest* req) {
  if (req->header("Origin") == "http://" + req->host()) return true;
  req->send(403, "text/plain", "Open Lua Studio on the tree.");
  return false;
}
bool change(const String& generation, const String& key, const String& value) {
  Guard lock(mutex);
  if (!session.active || generation != String(session.generation)) return false;
  for (int i = 0; i < session.description.count; ++i) {
    const Control& c = session.description.controls[i];
    if (key != c.key) continue;
    int n = value.toInt();
    if (String(n) != value || !c.accepts(n)) return false;
    session.values[i] = n;
    return true;
  }
  return false;
}
}

void routes(AsyncWebServer& server) {
  server.on("/lua/files", HTTP_GET, [](AsyncWebServerRequest* req) {
    JsonDocument doc;
    auto names = doc.to<JsonArray>();
    File dir = LittleFS.open("/");
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
      String name = f.name();
      if (!f.isDirectory() && validFilename(name)) names.add(name);
    }
    sendJson(req, doc);
  });
  server.on("/lua/source", HTTP_GET, [](AsyncWebServerRequest* req) {
    const String& name = req->arg("file");
    if (!validFilename(name)) return req->send(400, "text/plain", "Invalid filename.");
    req->send(LittleFS, String("/") + name, "text/plain", true);
  });
  // Stage a complete bounded request before touching a previous working file.
  // AsyncWebServer frees _tempObject on request completion or disconnect.
  server.on("/lua/upload", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (!sameOrigin(req)) return;
    const String& name = req->arg("file");
    size_t bytes = req->contentLength();
    if (!validFilename(name) || !bytes || bytes > maxSource || !req->_tempObject)
      return req->send(400, "text/plain", "Expected a Lua file of 1 to 12288 bytes.");
    const char* temp = "/lua-upload.tmp";
    File f = LittleFS.open(temp, "w");
    bool written = f && f.write(static_cast<uint8_t*>(req->_tempObject), bytes) == bytes;
    f.close();
    if (!written || !LittleFS.rename(temp, String("/") + name)) {
      LittleFS.remove(temp);
      return req->send(500, "text/plain", "Could not save script. Check free space.");
    }
    req->send(200, "text/plain", "Saved");
  }, nullptr, [](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
    if (!total || total > maxSource || index > total || len > total - index) return;
    if (!index && req->contentType() == "application/octet-stream" &&
        req->header("Origin") == "http://" + req->host()) req->_tempObject = malloc(total);
    if (req->_tempObject) memcpy(static_cast<uint8_t*>(req->_tempObject) + index, data, len);
  });
  server.on("/lua/state", HTTP_GET, state);
  server.on("/lua/run", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (!sameOrigin(req)) return;
    String name = req->arg("file");
    if (!validFilename(name) || !LittleFS.exists(String("/") + name)) {
      req->send(400, "text/plain", "Choose an existing Lua file.");
      return;
    }
    {
      Guard lock(mutex);
      reset();
      name.toCharArray(session.file, filenameSize);
      session.loading = true;
      requested = true;
    }
    req->send(202, "text/plain", "Loading");
  });
  server.on("/lua/stop", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (!sameOrigin(req)) return;
    stop();
    req->send(200, "text/plain", "Stopped");
  });
  server.on("/lua/set", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (!sameOrigin(req)) return;
    if (!change(req->arg("generation"), req->arg("key"), req->arg("value"))) {
      req->send(409, "text/plain", "Invalid control or effect changed. Refresh and try again.");
      return;
    }
    req->send(200, "text/plain", "OK");
  });
  // This server also matches subpaths. Register the page after its API.
  server.on("/lua", HTTP_GET, [](AsyncWebServerRequest* req) {
    req->send(LittleFS, "/lua.html", "text/html");
  });
}

void stop() {
  Guard lock(mutex);
  reset();
}
bool usesAudio() { return listening.load(); }

bool render(uint32_t elapsed, const AudioFrame& audio) {
  static Effect effect;
  static uint32_t rgb[NUM_LEDS];
  if (!requested.load()) {
    effect.close();
    return false;
  }
  char file[filenameSize];
  int values[maxControls];
  uint32_t generation;
  bool load;
  {
    Guard lock(mutex);
    if (!requested) return false;
    load = session.loading;
    generation = session.generation;
    memcpy(file, session.file, sizeof(file));
    memcpy(values, session.values, sizeof(values));
  }
  // Only this task touches Lua. Never hold the session lock across I/O, VM
  // execution or FastLED output. A newer request supersedes in-flight work.
  bool ok = true;
  const char* error = nullptr;
  if (load) {
    effect.close();
    ok = loadFile(effect, file, error);
    if (ok) {
      const auto& info = effect.description();
      for (int i = 0; i < info.count; ++i) values[i] = info.controls[i].initial;
    }
  }
  uint32_t start = micros();
  if (ok) ok = effect.frame(elapsed, values, audio, renderMapPoints(), rgb);
  uint32_t cost = micros() - start;
  {
    Guard lock(mutex);
    if (generation != session.generation) return false;
    session.loading = false;
    if (!ok) {
      session.active = requested = listening = false;
      snprintf(session.error, sizeof(session.error), "%s", error ? error : effect.error());
      return false;
    }
    if (load) {
      session.description = effect.description();
      memcpy(session.values, values, sizeof(values));
      session.active = true;
      listening = session.description.audio;
    }
    session.renderUs = cost;
    session.memory = effect.memory();
  }
  for (int i = 0; i < NUM_LEDS; ++i) leds[i] = CRGB(rgb[i]);
  return true;
}
}
