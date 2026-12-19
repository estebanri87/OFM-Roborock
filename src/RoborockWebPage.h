#pragma once
#include "RoborockConfig.h"
#if defined(OPENKNX_ROBOROCK) && defined(OPENKNX_WEBSERVER)
#include "knxprod.h"
#include <cstddef>
#include <cstdint>
#include <string>

class RoborockModule;

namespace OpenKNX
{
    namespace Network
    {
        class WebRequest;
        class WebResponse;
    } // namespace Network
} // namespace OpenKNX

// Statusseite /rob im WebInterface von OFM-Network: Zustand je Roboter und vier Testknöpfe.
// Live-Daten gehen über den gemeinsamen UI-Socket (Schlüssel "rob").
class RoborockWebPage
{
  public:
    explicit RoborockWebPage(RoborockModule &module)
        : _module(module) {}

    void setup();
    // Vom Modul-loop() aufgerufen: sendet geänderte Kanäle an offene Seiten.
    void loop();

  private:
    void handleStatus(OpenKNX::Network::WebRequest &req, OpenKNX::Network::WebResponse &res);
    void handleCommand(OpenKNX::Network::WebRequest &req, OpenKNX::Network::WebResponse &res);
    std::string rowJson(uint8_t channelIndex);

    RoborockModule &_module;
    size_t _sentHash[ROB_ChannelCount] = {}; // Hash der zuletzt gesendeten Zeile je Kanal
    uint32_t _lastSentMs = 0;
    volatile bool _sendAll = false;
};

#endif
