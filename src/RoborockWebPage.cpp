#include "RoborockConfig.h"
#if defined(OPENKNX_ROBOROCK) && defined(OPENKNX_WEBSERVER)

#include "RoborockWebPage.h"
#include "NetworkModule.h"
#include "OpenKNX/Charset.hpp"
#include "OpenKNX/Network/Webserver/WebRequest.h"
#include "OpenKNX/Network/Webserver/WebResponse.h"
#include "OpenKNX/Network/Webserver/Webserver.h"
#include "RoborockChannel.h"
#include "RoborockModule.h"
#include <functional>

using namespace OpenKNX::Network;

namespace
{
    std::string htmlEscape(const std::string &s)
    {
        std::string r;
        r.reserve(s.size());
        for (char c : s)
        {
            switch (c)
            {
                case '&': r += "&amp;"; break;
                case '<': r += "&lt;"; break;
                case '>': r += "&gt;"; break;
                case '"': r += "&quot;"; break;
                case '\'': r += "&#39;"; break;
                default: r += c; break;
            }
        }
        return r;
    }

    std::string jsonEscape(const std::string &s)
    {
        std::string r;
        r.reserve(s.size());
        for (char c : s)
        {
            if (c == '"' || c == '\\') r += '\\';
            if ((uint8_t)c < 0x20) continue; // Steuerzeichen haben in der Anzeige nichts verloren
            r += c;
        }
        return r;
    }

    // Beschreibung des Kanals aus der ETS (ISO-8859-15) -> UTF-8
    std::string channelName(uint8_t channelIndex)
    {
        const char *s = (const char *)knx.paramData(ROB_ParamBlockOffset + channelIndex * ROB_ParamBlockSize + ROB_CHName);
        std::string r;
        OpenKNX::Charset::encodeUtf8(r, s, strnlen(s, ROB_CHNameLength));
        return r;
    }

    void sendHtml(WebResponse &res, const std::string &html)
    {
        res.setContentType("text/html; charset=UTF-8");
        res.setLayout(true);
        res.setActiveMenu("/rob");
        res.send(html.c_str());
    }

    void sendBack(WebResponse &res, const char *message)
    {
        std::string html = "<div class='container'><meta http-equiv='refresh' content='1;url=/rob'>";
        html += "<h1>Roborock</h1><p>" + std::string(message) + "</p><p><a href='/rob'>Zurück</a></p></div>";
        sendHtml(res, html);
    }

    std::string percentText(int value)
    {
        return value < 0 ? "-" : std::to_string(value) + " %";
    }

    // Die Zellen einer Kanalzeile, die sich im Betrieb ändern. Dieselben Texte gehen als
    // HTML in die Seite und als JSON über den UI-Socket.
    constexpr uint8_t CELLS = 11;
    const char *const CELL_KEY[CELLS] = {"on", "id", "st", "bat", "fan", "err", "mb", "sb", "fi", "se", "res"};

    struct RowText
    {
        std::string text[CELLS];
        const char *onlineClass;
        const char *errorClass;
    };

    RowText rowText(const RoborockChannel &channel)
    {
        static const char *const FAN_LEVEL[4] = {"Leise", "Standard", "Stark", "Max"};
        RoborockChannelStatus s;
        channel.status(s);
        RowText t;
        t.text[0] = !s.configured ? "IP/Token ungültig" : s.reachable ? "erreichbar" : "nicht erreichbar";
        t.onlineClass = s.reachable ? "green" : "red";
        t.text[1] = s.deviceId ? std::to_string(s.deviceId) : "-";
        t.text[2] = s.state < 0 ? "-" : s.stateText;
        t.text[3] = percentText(s.battery);
        if (s.fanLevel >= 0)
            t.text[4] = FAN_LEVEL[s.fanLevel];
        else
            t.text[4] = s.fanPower < 0 ? "-" : std::to_string(s.fanPower);
        t.text[5] = s.errorCode < 0 ? "-" : s.errorText;
        t.errorClass = s.errorCode < 0 ? "gray" : s.errorCode == 0 ? "green" : "red";
        for (uint8_t i = 0; i < 4; i++) t.text[6 + i] = percentText(s.consumables[i]);
        t.text[10] = s.lastResult;
        return t;
    }
} // namespace

void RoborockWebPage::setup()
{
    openknxNetwork.webserver.addMenuItem("Roborock", "/rob", 61);
    openknxNetwork.webserver.addRoute(WEB_GET, "/rob", [this](WebRequest &req, WebResponse &res) { handleStatus(req, res); });
    openknxNetwork.webserver.addRoute(WEB_GET, "/rob/cmd", [this](WebRequest &req, WebResponse &res) { handleCommand(req, res); });
    // Neu verbundene Seite: alle Zeilen einmal senden. Hier nur merken, gesendet wird im loop().
    openknxNetwork.webserver.ui.receiveMessage([this](const char *key, const char *data, size_t len) {
        (void)data;
        (void)len;
        if (strcmp(key, "connect") == 0) _sendAll = true;
    });
}

std::string RoborockWebPage::rowJson(uint8_t channelIndex)
{
    auto channel = static_cast<RoborockChannel *>(_module.getChannel(channelIndex));
    if (channel == nullptr) return "";
    RowText t = rowText(*channel);
    std::string json = "{\"id\":\"c" + std::to_string(channelIndex + 1) + "\",\"f\":{";
    for (uint8_t i = 0; i < CELLS; i++)
    {
        if (i) json += ",";
        json += "\"" + std::string(CELL_KEY[i]) + "\":\"" + jsonEscape(t.text[i]) + "\"";
    }
    json += "},\"c\":{\"on\":\"" + std::string(t.onlineClass) + "\",\"err\":\"" + std::string(t.errorClass) + "\"}}";
    return json;
}

void RoborockWebPage::loop()
{
    auto &webserver = openknxNetwork.webserver;
    if (!webserver.ui.hasClients()) return;
    if (millis() - _lastSentMs < 500) return;
    _lastSentMs = millis();

    const bool all = _sendAll;
    _sendAll = false;
    for (uint8_t i = 0; i < ROB_ChannelCount; i++)
    {
        if (_module.getChannel(i) == nullptr) continue;
        std::string json = rowJson(i);
        // Geändert hat sich ein Kanal, wenn seine Zeile anders aussieht als die zuletzt gesendete.
        const size_t hash = std::hash<std::string>{}(json);
        if (!all && hash == _sentHash[i]) continue;
        // Sendepuffer voll: beim nächsten Durchlauf weitermachen
        if (!webserver.txFits("rob", json.size()))
        {
            if (all) _sendAll = true;
            return;
        }
        webserver.ui.sendMessage("rob", json.c_str(), json.size());
        _sentHash[i] = hash;
    }
}

void RoborockWebPage::handleStatus(WebRequest &req, WebResponse &res)
{
    (void)req;
    std::string html = "<div class='container'><h1>Roborock</h1>";
    html += "<table><thead><tr><th>Kanal</th><th>Name</th><th>IP</th><th>Status</th><th>Geräte-ID</th><th>Zustand</th><th>Akku</th>"
            "<th>Saugstufe</th><th>Fehler</th><th>Hauptbürste</th><th>Seitenbürste</th><th>Filter</th><th>Sensoren</th>"
            "<th>Letztes Ergebnis</th><th>Test</th></tr></thead><tbody>";
    uint8_t shown = 0;
    for (uint8_t i = 0; i < ROB_ChannelCount; i++)
    {
        auto channel = static_cast<RoborockChannel *>(_module.getChannel(i));
        if (channel == nullptr) continue;
        shown++;
        RoborockChannelStatus s;
        channel->status(s);
        RowText t = rowText(*channel);
        const std::string n = std::to_string(i + 1);
        html += "<tr id='c" + n + "'><td>" + n + "</td><td>" + htmlEscape(channelName(i)) + "</td><td>" + (s.ip[0] ? htmlEscape(s.ip) : "-") + "</td>";
        for (uint8_t k = 0; k < CELLS; k++)
        {
            html += "<td data-f='" + std::string(CELL_KEY[k]) + "'";
            if (k == 0) html += " class='" + std::string(t.onlineClass) + "'";
            if (k == 5) html += " class='" + std::string(t.errorClass) + "'";
            html += ">" + htmlEscape(t.text[k]) + "</td>";
        }
        const std::string cmd = "<a href='/rob/cmd?ch=" + n + "&amp;c=";
        html += "<td>" + cmd + "1'>Start</a> · " + cmd + "2'>Pause</a> · " + cmd + "3'>Zur Station</a> · " + cmd + "4'>Suchen</a></td></tr>";
    }
    if (shown == 0)
        html += "<tr><td colspan='15'>Kein Kanal aktiviert.</td></tr>";
    html += "</tbody></table>";
    html += "<p class='gray'>Hauptbürste, Seitenbürste, Filter und Sensoren zeigen die Restlaufzeit. „Suchen“ lässt den Roboter eine Ansage abspielen.</p>";

    // base.js wird mit defer geladen: OpenKNX gibt es erst ab DOMContentLoaded.
    html += "<script>document.addEventListener('DOMContentLoaded',function(){OpenKNX.on('rob',function(d){"
            "var j=JSON.parse(d);if(j.reload){location.reload();return;}"
            "var r=document.getElementById(j.id);if(!r)return;"
            "for(var k in j.f){var c=r.querySelector('[data-f=\"'+k+'\"]');if(c){c.textContent=j.f[k];if(j.c&&j.c[k])c.className=j.c[k];}}"
            "});});</script>";
    html += "</div>";
    sendHtml(res, html);
}

void RoborockWebPage::handleCommand(WebRequest &req, WebResponse &res)
{
    const int channelNumber = atoi(req.getQueryParam("ch").c_str());
    const int command = atoi(req.getQueryParam("c").c_str());
    RoborockChannel *channel = nullptr;
    if (channelNumber >= 1 && channelNumber <= ROB_ChannelCount)
        channel = static_cast<RoborockChannel *>(_module.getChannel(channelNumber - 1));
    if (channel == nullptr || command < RoborockChannel::WebStart || command > RoborockChannel::WebLocate)
    {
        sendBack(res, "Unbekannter Kanal oder Befehl.");
        return;
    }
    // Der Befehl wird nur eingereiht, gesendet wird er im loop() des Kanals.
    if (!channel->webCommand((uint8_t)command))
    {
        sendBack(res, "Der Roboter ist nicht erreichbar oder der Befehlspuffer ist voll.");
        return;
    }
    sendBack(res, "Der Befehl wurde an den Roboter gegeben.");
}

#endif
