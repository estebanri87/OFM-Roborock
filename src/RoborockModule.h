#pragma once
#include "RoborockConfig.h"
#ifdef OPENKNX_ROBOROCK

#include "ROBChannelOwnerModule.h"
#include "RoborockKo.h"
#include "RoborockWebPage.h"

// Roborock vacuum robots (classic miIO API, e.g. S5) on the KNX bus, locally over UDP
// without cloud. One channel per robot.
class RoborockModule : public ROBChannelOwnerModule
{
  public:
    RoborockModule();

    const std::string name() override;
    const std::string version() override;

    OpenKNX::Channel *createChannel(uint8_t _channelIndex) override;

#if defined(OPENKNX_WEBSERVER)
    // Nur für die Webseite überschrieben; beide werden nur bei programmiertem Gerät aufgerufen.
    void setup() override;
    void loop() override;
#endif

    void showHelp() override;
    bool processCommand(const std::string command, bool debugKo) override;

    // Short status text for the module object "Diagnose" (max. 14 characters).
    void setDiag(const char *text);

  private:
    Roborock::LastText _lastDiag;
#if defined(OPENKNX_WEBSERVER)
    RoborockWebPage _webPage{*this};
#endif
};

extern RoborockModule openknxRoborockModule;

#endif // OPENKNX_ROBOROCK
