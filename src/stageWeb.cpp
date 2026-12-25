#include "stageWeb.h"
#include "stage.h"
#include <Preferences.h>

namespace {
using namespace Stage;
Preferences prefs;
bool ready = false, boot = false;
Show draft{}; // owned by the asynchronous control task, never the renderer
bool parseStep(JsonArray a, Step& s) {
  if (a.size() != Count)
    return false;
  int i = 0;
  for (JsonVariant v : a) {
    if (!v.is<int32_t>())
      return false;
    s[i++] = v.as<int32_t>();
  }
  return valid(s);
}
void announce() {
  sendMessageToClients("{\"type\":\"Mode\",\"value\":" + String(RuntimeSettings::frame().mode) + "}");
}
void putStep(JsonArray a, const Step& s) {
  for (int value : s.v)
    a.add(value);
}
bool readShow() {
  if (!ready || prefs.getBytesLength("show-v1") != sizeof(draft))
    return false;
  return prefs.getBytes("show-v1", &draft, sizeof(draft)) == sizeof(draft) && valid(draft);
}
} // namespace
void setupStageWeb() {
  ready = prefs.begin("director", false);
  if (!readShow())
    christmas(draft);
  load(draft);
  if (ready) {
    Step s{};
    if (prefs.getBytesLength("start-v1") == sizeof(s) &&
        prefs.getBytes("start-v1", &s, sizeof(s)) == sizeof(s) && valid(s) && s[ModeId] == Ignition) {
      configure(s);
      boot = prefs.getBool("enabled", false);
      if (boot)
        activate(Ignition);
    }
  }
  server.on("/show-schema", HTTP_GET, [](AsyncWebServerRequest* r) {
    auto* out = r->beginResponseStream("application/json", 10240);
    describe([](const char* part, void* dest) { static_cast<AsyncResponseStream*>(dest)->print(part); },
             out);
    r->send(out);
  });
  for (const char* url : {"/director", "/wand"})
    server.on(url, HTTP_GET,
              [](AsyncWebServerRequest* r) { r->send(LittleFS, "/director.html", "text/html"); });
  server.on("/stage.mjs", HTTP_GET,
            [](AsyncWebServerRequest* r) { r->send(LittleFS, "/stage.mjs", "text/javascript"); });
  server.on("/stage.css", HTTP_GET,
            [](AsyncWebServerRequest* r) { r->send(LittleFS, "/stage.css", "text/css"); });
}
void stageControl(JsonDocument& doc, AsyncWebSocketClient* client) {
  const char* op = doc["op"] | "";
  if (!strcmp(op, "touch")) {
    if (RuntimeSettings::frame().mode == Wand && doc["id"].is<uint8_t>() && doc["action"].is<uint8_t>())
      touch({doc["id"].as<uint8_t>(), doc["action"].as<uint8_t>(), doc["x"] | 0.f, doc["h"] | .5f,
             doc["velocity"] | 0.f});
    return;
  }
  if (client->queueIsFull())
    return;
  auto fail = [&]() {
    client->text("{\"type\":\"Stage\",\"error\":\"Invalid settings or storage unavailable\"}");
  };
  JsonDocument out;
  out["type"] = "Stage";
  out["op"] = op;
  if (!strcmp(op, "play") || !strcmp(op, "save")) {
    JsonArray rows = doc["steps"].as<JsonArray>();
    if (!rows || !rows.size() || rows.size() > Capacity)
      return fail();
    draft.count = rows.size();
    draft.loop = doc["loop"] | false;
    draft.shuffle = doc["shuffle"] | false;
    int i = 0;
    for (JsonVariant row : rows)
      if (!parseStep(row.as<JsonArray>(), draft.steps[i++]))
        return fail();
    if (!valid(draft))
      return fail();
    if (!strcmp(op, "save")) {
      if (!ready || prefs.putBytes("show-v1", &draft, sizeof(draft)) != sizeof(draft))
        return fail();
    }
    load(draft);
    if (!strcmp(op, "play")) {
      command(Play);
      announce();
    }
  } else if (!strcmp(op, "load")) {
    if (!readShow())
      christmas(draft);
    auto rows = out["steps"].to<JsonArray>();
    for (int i = 0; i < draft.count; i++)
      putStep(rows.add<JsonArray>(), draft.steps[i]);
    out["loop"] = bool(draft.loop);
    out["shuffle"] = bool(draft.shuffle);
  } else if (!strcmp(op, "profile")) {
    const int m = doc["mode"] | -1;
    if (!EffectModes::valid(m) || m == Director)
      return fail();
    putStep(out["step"].to<JsonArray>(), configuration(m));
    out["boot"] = boot;
  } else if (!strcmp(op, "live") || !strcmp(op, "mix") || !strcmp(op, "boot")) {
    Step s;
    if (!parseStep(doc["step"].as<JsonArray>(), s))
      return fail();
    if (!strcmp(op, "boot")) {
      bool enable = doc["enabled"] | false;
      if (s[ModeId] != Ignition || !ready || prefs.putBytes("start-v1", &s, sizeof(s)) != sizeof(s) ||
          !prefs.putBool("enabled", enable))
        return fail();
      boot = enable;
    }
    configure(s);
    if (!strcmp(op, "live")) {
      activate(s[ModeId]);
      announce();
    }
  } else if (!strcmp(op, "pause"))
    command(Pause);
  else if (!strcmp(op, "resume"))
    command(Resume);
  else if (!strcmp(op, "restart")) {
    command(Restart);
    announce();
  } else if (!strcmp(op, "skip"))
    command(Next);
  else if (!strcmp(op, "stop")) {
    command(Stop);
    announce();
  } else if (strcmp(op, "status"))
    return fail();
  Status state = status();
  out["mode"] = RuntimeSettings::frame().mode;
  out["index"] = state.index;
  out["elapsed"] = state.elapsed;
  out["paused"] = state.paused;
  out["finished"] = state.finished;
  String message;
  serializeJson(out, message);
  client->text(message);
}
