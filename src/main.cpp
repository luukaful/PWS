#include <Arduino.h>
#include "GameManager.h"
#include "InputSystem.h"
#include "Scherm.h"
#include "RaylibTftPort.h"
#include "games/VierkantGame.h"
#include "games/snake/SnakeGame.h"

namespace {

    constexpr uint32_t FRAME_INTERVAL_MS = 16; // Bovengrens van ongeveer 62,5 FPS.
    constexpr uint32_t DIAGNOSTIEK_INTERVAL_MS = 1000;

    pws::Scherm scherm;
    pws::InputSystem inputSystem;
    pws::AudioSystem audioSystem;
    pws::GameManager gameManager;
    pws::VierkantGame vierkantGame;
    pws::SnakeGame snakeGame{audioSystem};

    uint32_t laatsteFrameMs = 0;
    uint32_t fpsTimerMs = 0;
    uint32_t updateAantal = 0;
    uint32_t renderAantal = 0;
    uint64_t tekenTotaalUs = 0;
    uint64_t vergelijkTotaalUs = 0;
    uint64_t verstuurTotaalUs = 0;
    uint64_t pixelTotaal = 0;
    uint32_t transfers = 0;

    void toonDiagnostiek(uint32_t nuMs) {
        const uint32_t verstrekenMs = nuMs - fpsTimerMs;
        if (verstrekenMs < DIAGNOSTIEK_INTERVAL_MS) {
            return;
        }

        const float updatesPerSec = updateAantal * 1000.0f / verstrekenMs;
        const float rendersPerSec = renderAantal * 1000.0f / verstrekenMs;
        const float tekenMs = renderAantal > 0
            ? static_cast<float>(tekenTotaalUs) / renderAantal / 1000.0f
            : 0.0f;

        const float deler = renderAantal > 0 ? static_cast<float>(renderAantal) : 1.0f;
        // Alle tijden zijn gemiddelden per getekend frame, ook frames zonder transfer.
        Serial.printf(
            "Updates/s: %.1f | Renders/s: %.1f | Render: %.2f ms | Vergelijk: %.2f ms | "
            "TFT: %.2f ms | Pixels/frame: %.0f | Transfers: %lu | Vrij PSRAM: %lu\n",
            updatesPerSec, rendersPerSec, tekenMs, vergelijkTotaalUs / deler / 1000.0f,
            verstuurTotaalUs / deler / 1000.0f, pixelTotaal / deler,
            static_cast<unsigned long>(transfers),
            static_cast<unsigned long>(ESP.getFreePsram()));

        updateAantal = 0;
        renderAantal = 0;
        tekenTotaalUs = 0;
        vergelijkTotaalUs = 0;
        verstuurTotaalUs = 0;
        pixelTotaal = 0;
        transfers = 0;
        fpsTimerMs = nuMs;
    }

} // namespace

void setup() {
    Serial.begin(115200);

    if (!scherm.begin()) {
        Serial.println("Scherminitialisatie mislukt!");
        while (true) {
            delay(1000);
        }
    }

    inputSystem.begin();

    if (!audioSystem.begin()) {
        Serial.println("Audio initialiseren mislukt!");
    } else {
        Serial.println("Audio geinitialiseerd.");
        audioSystem.setVolume(0.1f);
        audioSystem.play("/eat.wav");
    }

    gameManager.voegGameToe("Snake", snakeGame);
    gameManager.voegGameToe("Vierkant", vierkantGame);
    gameManager.begin();

    Serial.println("Console met raylib gestart!");
    laatsteFrameMs = millis();
    fpsTimerMs = laatsteFrameMs;
}

void loop() {
    const uint32_t nuMs = millis();
    const uint32_t verstrekenMs = nuMs - laatsteFrameMs;
    if (verstrekenMs < FRAME_INTERVAL_MS) {
        delay(1);
        return;
    }
    laatsteFrameMs = nuMs;

    // Een lange hapering mag de speler niet ineens over het hele scherm sturen.
    const float deltaTijd = (verstrekenMs > 100 ? 100 : verstrekenMs) / 1000.0f;
    inputSystem.updateKnopStates();
    gameManager.update(deltaTijd, inputSystem, scherm);

    ++updateAantal;

    // Sla ook het wissen en vergelijken van de framebuffer over bij stilstaand beeld.
    if (gameManager.moetRenderen()) {
        const uint32_t tekenStartUs = micros();
        scherm.beginFrame();
        gameManager.render(scherm);
        scherm.endFrame();
        tekenTotaalUs += micros() - tekenStartUs;
        const pws::SchermTransferMeting meting = pws::laatsteSchermTransfer();
        vergelijkTotaalUs += meting.vergelijkenUs;
        verstuurTotaalUs += meting.versturenUs;
        pixelTotaal += meting.verstuurdePixels;
        if (meting.verstuurdePixels > 0) ++transfers;
        ++renderAantal;
    }

    toonDiagnostiek(millis());
}
