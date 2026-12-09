#include "setup_page.h"

#include <cstdio>

#include "websocket.h"  // htmlEscape

namespace pm {

namespace {

std::string field(const std::map<std::string, std::string>& f, const char* k) {
  auto it = f.find(k);
  return it == f.end() ? std::string() : it->second;
}

std::string jsonString(const std::string& s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c < 0x20) {
      char b[8];
      std::snprintf(b, sizeof(b), "\\u%04x", c);
      out += b;
    } else {
      out += static_cast<char>(c);
    }
  }
  return out + "\"";
}

const char* wifiText(WifiState w) {
  switch (w) {
    case WifiState::Connecting: return "joining";
    case WifiState::Connected: return "connected";
    default: return "not set";
  }
}

const char* ntripText(NtripState n) {
  switch (n) {
    case NtripState::Waiting: return "waiting";
    case NtripState::Connecting: return "connecting";
    case NtripState::Streaming: return "streaming";
    default: return "not set";
  }
}

const char* resultText(NtripResult r) {
  switch (r) {
    case NtripResult::Ok: return "ok";
    case NtripResult::ConnectFailed: return "could not connect";
    case NtripResult::Unauthorized: return "login refused";
    case NtripResult::NoMountpoint: return "mountpoint unknown or offline";
    case NtripResult::Refused: return "refused";
    case NtripResult::Timeout: return "timed out";
    case NtripResult::Closed: return "closed";
    default: return "";
  }
}

}  // namespace

SetupResult applySetupForm(const Settings& saved, const std::map<std::string, std::string>& form) {
  SetupResult r;
  Settings next = saved;
  SecretsGiven given;
  auto set = [&](const char* key, const std::string& value) {
    std::string why = setSetting(next, key, value);
    if (!why.empty()) r.messages.push_back(std::string(key) + ": " + why);
  };
  for (const char* k : {"ssid", "host", "port", "mount"}) {
    std::string v = field(form, k);
    if (!v.empty()) set(k, v);
  }
  if (field(form, "open") == "1") {
    set("pass", "");
    given.wifiPass = true;
  } else if (!field(form, "pass").empty()) {
    set("pass", field(form, "pass"));
    given.wifiPass = true;
  }
  if (!field(form, "user").empty()) {
    set("user", field(form, "user"));
    given.user = true;
  }
  if (!field(form, "ntrippass").empty()) {
    set("ntrippass", field(form, "ntrippass"));
    given.casterPass = true;
  }
  if (form.count("ntrip")) {
    set("ntrip", field(form, "ntrip"));
    set("gga", field(form, "gga") == "1" ? "1" : "0");  // an unticked box is simply missing
  }
  if (!r.messages.empty()) return r;
  r.messages = guardSecrets(saved, next, given);
  r.ok = true;
  r.settings = next;
  return r;
}

std::string setupPageHtml(const Settings& s, const std::vector<std::string>& messages, bool saved) {
  std::string h;
  h += "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
       "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
       "<title>PitchRTK setup</title><style>"
       "body{font-family:system-ui,sans-serif;max-width:32em;margin:1em auto;padding:0 1em;line-height:1.4}"
       "label{display:block;margin-top:.8em;font-weight:600}"
       "input,select{width:100%;padding:.5em;font-size:1em;box-sizing:border-box}"
       "input[type=checkbox]{width:auto}"
       "button{margin-top:1.2em;padding:.7em 1.4em;font-size:1em}"
       ".msg{padding:.6em;border-radius:4px;background:#eef}.err{background:#fdd}.ok{background:#dfd}"
       "#st{padding:.6em;background:#f4f4f4;border-radius:4px}small{color:#555}"
       "</style></head><body><h1>PitchRTK setup</h1>";
  if (!messages.empty() || saved) {
    h += std::string("<div class=\"msg ") + (saved ? "ok" : "err") + "\">";
    if (saved) h += "<p>Saved.</p>";
    for (auto& m : messages) h += "<p>" + htmlEscape(m) + "</p>";
    h += "</div>";
  }
  h += "<div id=\"st\">Checking the rover...</div>";
  h += "<form method=\"post\" action=\"/setup\"><h2>Phone hotspot</h2>";
  h += "<label for=\"ssid\">Hotspot name</label><input id=\"ssid\" name=\"ssid\" maxlength=\"32\" value=\"" +
       htmlEscape(s.ssid) + "\">";
  h += "<label for=\"pass\">Hotspot password</label><input id=\"pass\" name=\"pass\" type=\"password\" "
       "maxlength=\"63\" autocomplete=\"off\" placeholder=\"" +
       std::string(s.wifiPass.empty() ? "not saved" : "saved: leave empty to keep") + "\">";
  h += "<label><input type=\"checkbox\" name=\"open\" value=\"1\"> Hotspot has no password</label>";
  h += "<h2>Corrections (NTRIP caster)</h2>";
  h += "<label for=\"host\">Caster</label><input id=\"host\" name=\"host\" maxlength=\"63\" placeholder=\"rtk2go.com\" "
       "value=\"" + htmlEscape(s.host) + "\">";
  h += "<label for=\"port\">Port</label><input id=\"port\" name=\"port\" inputmode=\"numeric\" value=\"" +
       std::to_string(s.port) + "\">";
  h += "<label for=\"mount\">Mountpoint</label><input id=\"mount\" name=\"mount\" maxlength=\"63\" value=\"" +
       htmlEscape(s.mount) + "\">";
  h += "<label for=\"user\">User (RTK2go wants an email address)</label><input id=\"user\" name=\"user\" "
       "type=\"password\" maxlength=\"63\" autocomplete=\"off\" placeholder=\"" +
       std::string(s.user.empty() ? "not saved" : "saved: leave empty to keep") + "\">";
  h += "<label for=\"ntrippass\">Caster password</label><input id=\"ntrippass\" name=\"ntrippass\" type=\"password\" "
       "maxlength=\"63\" autocomplete=\"off\" placeholder=\"leave empty to keep\">";
  h += std::string("<label for=\"ntrip\">NTRIP version</label><select id=\"ntrip\" name=\"ntrip\">") +
       "<option value=\"1\"" + (s.ntripVersion == 1 ? " selected" : "") + ">1 (RTK2go)</option>" +
       "<option value=\"2\"" + (s.ntripVersion == 2 ? " selected" : "") + ">2</option></select>";
  h += std::string("<label><input type=\"checkbox\" name=\"gga\" value=\"1\"") + (s.sendGga ? " checked" : "") +
       "> Send our position to the caster (only if the mountpoint needs it)</label>";
  h += "<p><small>Changing the caster clears the saved user and caster password unless you type them again. "
       "Changing the hotspot name or password clears them too, and a new name clears the hotspot password."
       "</small></p>";
  h += "<button type=\"submit\">Save</button></form>";
  h += "<p><a href=\"/\">Back to the rover page</a></p>";
  h += "<script>"
       // The hotspot name is typed by whoever set the rover up: escape everything.
       "const e=x=>String(x).replace(/[&<>\"']/g,c=>'&#'+c.charCodeAt(0)+';');"
       "async function poll(){try{const s=await(await fetch('/status.json',{cache:'no-store'})).json();"
       "let t='Wi-Fi: '+e(s.wifi)+(s.ssid?' ('+e(s.ssid)+')':'');"
       "if(s.ip)t+='. Rover address: <b>http://'+e(s.ip)+'/</b>'+(s.hostname?' or http://'+e(s.hostname)+'/':'');"
       "t+='<br>Corrections: '+e(s.ntrip)+(s.ntrip_result?' ('+e(s.ntrip_result)+')':'')+'. Fix: '+e(s.fix)+', '+e(s.sats)+' satellites.';"
       "if(s.setup_network)t+='<br>Setup network '+e(s.setup_network)+' is on.';"
       "document.getElementById('st').innerHTML=t;}catch(e){document.getElementById('st').textContent="
       "'Lost contact with the rover. If it just joined your hotspot, connect to the hotspot and open the address above.';}}"
       "poll();setInterval(poll,2000);</script>";
  h += "</body></html>";
  return h;
}

std::string statusJson(const WebStatus& s) {
  std::string j = "{";
  j += "\"wifi\":" + jsonString(wifiText(s.wifi));
  j += ",\"ssid\":" + jsonString(s.ssid);
  j += ",\"ip\":" + jsonString(s.ip);
  j += ",\"hostname\":" + jsonString(s.hostname);
  j += ",\"setup_network\":" + jsonString(s.setupNetwork);
  j += ",\"ntrip\":" + jsonString(ntripText(s.ntrip));
  j += ",\"ntrip_result\":" + jsonString(resultText(s.ntripResult));
  j += ",\"fix\":" + std::to_string(s.fix);
  j += ",\"sats\":" + std::to_string(s.sats);
  j += ",\"rtcm_bytes\":" + std::to_string(s.rtcmBytes);
  j += "}";
  return j;
}

}  // namespace pm
