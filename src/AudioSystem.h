#ifndef PWS_AUDIOSYSTEM_H
#define PWS_AUDIOSYSTEM_H

#include <Arduino.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

namespace pws {

    constexpr uint8_t A_LRC  = 1;
    constexpr uint8_t A_BCLK = 2;
    constexpr uint8_t A_DIN  = 21;

    class AudioSystem {
    public:
        bool begin();

        // Speelt 8-48kHz, 16-bit PCM WAV uit SPIFFS (mono of stereo).
        // Een nieuw bestand onderbreekt het vorige.
        bool play(const char* path);
        void stop();

        // Softwarevolume: 0.0f (stil) t/m 1.0f (maximaal).
        void setVolume(float volume);

    private:
        struct Command {
            enum class Type : uint8_t { Play, Stop } type = Type::Stop;
            char path[64] = {};
        };

        QueueHandle_t commandQueue_ = nullptr;
        std::atomic<uint8_t> volumePercent_{35};
        bool started_ = false;

        static void taskEntry(void* context);
        void taskLoop();
        // true als tijdens de weergave een nieuw commando ontvangen is.
        bool playWav(const char* path, Command& nextCommand);
    };

} // namespace pws

#endif // PWS_AUDIOSYSTEM_H
