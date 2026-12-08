#pragma once

#include "reskate/sdk/sdk.hpp"

#include <memory>
#include <span>
#include <windows.h>
#include <mmsystem.h>

namespace reskate::studio {

struct AudioPreview {
    std::filesystem::path directory;
    ~AudioPreview();
    std::filesystem::path wave() const { return directory / L"preview.wav"; }
};

core::Result<std::shared_ptr<AudioPreview>> decode_audio_preview(
    const sdk::FrostbiteAssetManager& manager, std::span<const char> ebx, std::stop_token stop);

class AudioPlayer {
public:
    AudioPlayer() = default;
    ~AudioPlayer();
    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;
    MMRESULT play(const AudioPreview& preview);
    MMRESULT pause();
    void stop();

private:
    HWAVEOUT device_ = nullptr;
    WAVEHDR buffer_{};
    std::vector<char> samples_;
};

}  // namespace reskate::studio
