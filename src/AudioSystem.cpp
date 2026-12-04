#include "AudioSystem.h"

#include <SPIFFS.h>
#include <algorithm>
#include <cstring>
#include <driver/i2s.h>

namespace {

constexpr i2s_port_t AUDIO_PORT = I2S_NUM_0;
constexpr size_t AUDIO_FRAMES_PER_BLOCK = 256;

uint16_t readLE16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) |
           (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

struct WavInfo {
    uint16_t channels = 0;
    uint32_t sampleRate = 0;
    uint32_t dataBytes = 0;
};

bool readWavHeader(File& file, WavInfo& info) {
    uint8_t riff[12];
    if (file.read(riff, sizeof(riff)) != sizeof(riff) ||
        std::memcmp(riff, "RIFF", 4) != 0 ||
        std::memcmp(riff + 8, "WAVE", 4) != 0) {
        return false;
    }

    bool foundFormat = false;
    bool foundData = false;
    uint32_t dataStart = 0;

    while (static_cast<uint64_t>(file.position()) + 8 <= file.size()) {
        uint8_t chunk[8];
        if (file.read(chunk, sizeof(chunk)) != sizeof(chunk)) return false;

        const uint32_t length = readLE32(chunk + 4);
        const uint32_t start = file.position();
        const uint64_t end = static_cast<uint64_t>(start) + length;
        const uint64_t next = end + (length & 1u); // WAV-chunks zijn op 2 bytes uitgelijnd.
        if (end > file.size()) return false;

        if (std::memcmp(chunk, "fmt ", 4) == 0) {
            if (length < 16) return false;
            uint8_t fmt[16];
            if (file.read(fmt, sizeof(fmt)) != sizeof(fmt)) return false;

            const uint16_t codec = readLE16(fmt);
            info.channels = readLE16(fmt + 2);
            info.sampleRate = readLE32(fmt + 4);
            const uint16_t bits = readLE16(fmt + 14);
            if (codec != 1 || (info.channels != 1 && info.channels != 2) ||
                bits != 16 || info.sampleRate < 8000 || info.sampleRate > 48000) {
                return false;
            }
            foundFormat = true;
        } else if (std::memcmp(chunk, "data", 4) == 0) {
            dataStart = start;
            info.dataBytes = length;
            foundData = true;
        }

        if (foundFormat && foundData) break;
        if (next > file.size() || !file.seek(static_cast<uint32_t>(next))) return false;
    }

    return foundFormat && foundData && file.seek(dataStart);
}

} // namespace

namespace pws {

bool AudioSystem::begin() {
    if (started_) return true;

    // De bestanden moeten vooraf met "Upload Filesystem Image" zijn geüpload.
    if (!SPIFFS.begin(false)) {
        Serial.println("Audio: SPIFFS kon niet worden gemount.");
        return false;
    }

    i2s_config_t config{};
    config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX);
    config.sample_rate = 44100;
    config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    config.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
    config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    config.intr_alloc_flags = 0;
    config.dma_buf_count = 8;
    config.dma_buf_len = 256;
    config.use_apll = false;
    config.tx_desc_auto_clear = true;

    if (i2s_driver_install(AUDIO_PORT, &config, 0, nullptr) != ESP_OK) {
        Serial.println("Audio: I2S-driver kon niet starten.");
        return false;
    }

    i2s_pin_config_t pins{};
    pins.mck_io_num = I2S_PIN_NO_CHANGE;
    pins.bck_io_num = A_BCLK;
    pins.ws_io_num = A_LRC;
    pins.data_out_num = A_DIN;
    pins.data_in_num = I2S_PIN_NO_CHANGE;

    if (i2s_set_pin(AUDIO_PORT, &pins) != ESP_OK) {
        Serial.println("Audio: I2S-pinnen konden niet worden ingesteld.");
        i2s_driver_uninstall(AUDIO_PORT);
        return false;
    }

    commandQueue_ = xQueueCreate(1, sizeof(Command));
    if (commandQueue_ == nullptr) {
        i2s_driver_uninstall(AUDIO_PORT);
        Serial.println("Audio: geen ruimte voor opdrachtenqueue.");
        return false;
    }

    if (xTaskCreatePinnedToCore(taskEntry, "Audio", 8192, this, 2, nullptr, 0) != pdPASS) {
        vQueueDelete(commandQueue_);
        commandQueue_ = nullptr;
        i2s_driver_uninstall(AUDIO_PORT);
        Serial.println("Audio: audio-task kon niet starten.");
        return false;
    }

    started_ = true;
    Serial.println("Audio: klaar.");
    return true;
}

bool AudioSystem::play(const char* path) {
    if (!started_ || path == nullptr) return false;
    const size_t length = std::strlen(path);
    if (length == 0 || length >= sizeof(Command::path)) return false;

    Command command{};
    command.type = Command::Type::Play;
    std::memcpy(command.path, path, length + 1);
    return xQueueOverwrite(commandQueue_, &command) == pdTRUE;
}

void AudioSystem::stop() {
    if (!started_) return;
    Command command{};
    command.type = Command::Type::Stop;
    xQueueOverwrite(commandQueue_, &command);
}

void AudioSystem::setVolume(float volume) {
    if (!(volume >= 0.0f)) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    volumePercent_.store(static_cast<uint8_t>(volume * 100.0f));
}

void AudioSystem::taskEntry(void* context) {
    static_cast<AudioSystem*>(context)->taskLoop();
}

void AudioSystem::taskLoop() {
    Command command{};

    while (true) {
        if (xQueueReceive(commandQueue_, &command, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        // Stop alleen op verzoek. Wis de buffer niet na een normaal
        // afgelopen geluid, anders kunnen de laatste samples wegvallen.
        if (command.type == Command::Type::Stop) {
            i2s_zero_dma_buffer(AUDIO_PORT);
            continue;
        }

        while (command.type == Command::Type::Play) {
            Serial.printf("Audio: afspelen %s\n", command.path);
            Command next{};

            if (!playWav(command.path, next)) {
                // Het bestand is klaar of er is een fout opgetreden.
                // Laat de eventuele resterende DMA-samples uitspelen.
                break;
            }

            // playWav() werd onderbroken door een nieuwe opdracht.
            command = next;
            if (command.type == Command::Type::Stop) {
                i2s_zero_dma_buffer(AUDIO_PORT);
            }
        }
    }
}

bool AudioSystem::playWav(const char* path, Command& nextCommand) {
    File file = SPIFFS.open(path, FILE_READ);
    if (!file) {
        Serial.printf("Audio: bestand niet gevonden: %s\n", path);
        return false;
    }

    WavInfo wav{};
    if (!readWavHeader(file, wav)) {
        Serial.printf("Audio: geen ondersteunde 16-bit PCM WAV: %s\n", path);
        return false;
    }

    Serial.printf("Audio: WAV geopend | %lu Hz | %u kanalen | %lu bytes\n",
                  static_cast<unsigned long>(wav.sampleRate),
                  static_cast<unsigned>(wav.channels),
                  static_cast<unsigned long>(wav.dataBytes));

    if (i2s_set_clk(AUDIO_PORT, wav.sampleRate,
                    I2S_BITS_PER_SAMPLE_16BIT, I2S_CHANNEL_STEREO) != ESP_OK) {
        Serial.println("Audio: I2S-samplerate instellen mislukt.");
        return false;
    }

    // 16-bit samples. Stereo-uitvoer blijft in beide kanalen gelijk (mono speaker).
    int16_t input[AUDIO_FRAMES_PER_BLOCK * 2];
    int16_t output[AUDIO_FRAMES_PER_BLOCK * 2];
    const size_t frameBytes = wav.channels * sizeof(int16_t);
    size_t remaining = wav.dataBytes;

    while (remaining >= frameBytes) {
        // Reageer binnen maximaal ongeveer een audioblok op het volgende effect.
        if (xQueueReceive(commandQueue_, &nextCommand, 0) == pdTRUE) {
            i2s_zero_dma_buffer(AUDIO_PORT);
            return true;
        }

        const size_t wanted = std::min(remaining, AUDIO_FRAMES_PER_BLOCK * frameBytes);
        const size_t got = file.read(reinterpret_cast<uint8_t*>(input), wanted);
        const size_t frames = got / frameBytes;
        if (frames == 0) break;

        const int32_t volume = volumePercent_.load();
        for (size_t i = 0; i < frames; ++i) {
            const int32_t left = input[i * wav.channels];
            const int32_t right = wav.channels == 2 ? input[i * 2 + 1] : left;
            const int32_t mixed = (left + right) / 2;
            const int16_t scaled = static_cast<int16_t>((mixed * volume) / 100);
            output[i * 2] = scaled;
            output[i * 2 + 1] = scaled;
        }

        size_t written = 0;
        const size_t outputBytes = frames * 2 * sizeof(int16_t);
        if (i2s_write(AUDIO_PORT, output, outputBytes, &written, portMAX_DELAY) != ESP_OK ||
            written != outputBytes) {
            Serial.println("Audio: I2S-schrijfprobleem.");
            break;
        }
        remaining -= frames * frameBytes;
    }
    return false;
}

} // namespace pws
