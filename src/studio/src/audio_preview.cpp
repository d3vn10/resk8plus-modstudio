#include "audio_preview.hpp"

#include "reskate/sdk/ebx.hpp"

#include <windows.h>
#include <mmreg.h>
#include <objbase.h>

#include <fstream>

namespace reskate::studio {
namespace {

std::uint32_t big_endian(std::span<const char> bytes) {
    std::uint32_t value = 0;
    for (const unsigned char byte : bytes) {
        value = (value << 8) | byte;
    }
    return value;
}

std::span<char> find_sps(std::span<char> bytes, std::stop_token stop) {
    for (std::size_t offset = 0; offset + 12 <= bytes.size() && !stop.stop_requested(); ++offset) {
        const auto stream = bytes.subspan(offset);
        if (stream.front() != 'H') {
            continue;
        }
        const auto header_size = big_endian(stream.subspan(1, 3));
        if (header_size < 12 || header_size > stream.size() - 4 || stream[header_size] != 'D') {
            continue;
        }
        const auto header = big_endian(stream.subspan(4, 4));
        if ((header >> 28) == 1) {
            return stream;
        }
        // Skate's mono XAS header stores the sample rate in units of four Hz
        // and packs the frame count above six flag bits. The SPS blocks are unchanged.
        if (offset == 0 || (header & 0xff0000ff) != 0x34000010) {
            continue;
        }
        const auto rate = ((header >> 8) & 0xffff) * 4;
        const auto frames = big_endian(stream.subspan(8, 4)) >> 6;
        if (!rate || rate > 200000 || !frames) {
            continue;
        }
        const std::uint32_t words[] = {0x14000000 | rate, 0x40000000 | frames};
        for (std::size_t word = 0; word < std::size(words); ++word) {
            for (std::size_t byte = 0; byte < 4; ++byte) {
                stream[4 + word * 4 + byte] = static_cast<char>(words[word] >> (24 - byte * 8));
            }
        }
        return stream;
    }
    return {};
}

}  // namespace

AudioPreview::~AudioPreview() {
    std::error_code error;
    if (!directory.empty()) {
        std::filesystem::remove(directory / L"preview.sps", error);
        std::filesystem::remove(wave(), error);
        std::filesystem::remove(directory, error);
    }
}

AudioPlayer::~AudioPlayer() {
    stop();
}

MMRESULT AudioPlayer::play(const AudioPreview& preview) {
    if (device_ && !(buffer_.dwFlags & WHDR_DONE)) {
        return waveOutRestart(device_);
    }
    stop();
    std::ifstream file(preview.wave(), std::ios::binary);
    const auto read = [&file](std::span<char> bytes) {
        return static_cast<bool>(file.read(bytes.data(), static_cast<std::streamsize>(bytes.size())));
    };
    const auto size = [](const char* bytes) {
        return static_cast<DWORD>(static_cast<unsigned char>(bytes[0])) |
               (static_cast<DWORD>(static_cast<unsigned char>(bytes[1])) << 8) |
               (static_cast<DWORD>(static_cast<unsigned char>(bytes[2])) << 16) |
               (static_cast<DWORD>(static_cast<unsigned char>(bytes[3])) << 24);
    };
    char header[12];
    if (!read(header) || std::string_view(header, 4) != "RIFF" ||
        std::string_view(header + 8, 4) != "WAVE") {
        return WAVERR_BADFORMAT;
    }
    WAVEFORMATEXTENSIBLE format{};
    std::error_code error;
    const auto file_size = std::filesystem::file_size(preview.wave(), error);
    if (error || file_size < sizeof(header)) {
        return WAVERR_BADFORMAT;
    }
    auto remaining = file_size - sizeof(header);
    char chunk[8];
    while (remaining >= sizeof(chunk) && read(chunk)) {
        remaining -= sizeof(chunk);
        const auto length = size(chunk + 4);
        const auto padded = static_cast<std::uint64_t>(length) + (length & 1);
        if (padded > remaining) {
            return WAVERR_BADFORMAT;
        }
        const std::string_view tag(chunk, 4);
        if (tag == "fmt " && length >= 16 && length <= sizeof(format)) {
            if (!read({reinterpret_cast<char*>(&format), length})) {
                return WAVERR_BADFORMAT;
            }
            file.seekg(length & 1, std::ios::cur);
        } else if (tag == "data" && length && format.Format.nBlockAlign) {
            samples_.resize(length);
            if (!read(samples_)) {
                samples_.clear();
                return WAVERR_BADFORMAT;
            }
            auto result = waveOutOpen(&device_, WAVE_MAPPER, &format.Format, 0, 0, CALLBACK_NULL);
            if (result == MMSYSERR_NOERROR) {
                buffer_.lpData = samples_.data();
                buffer_.dwBufferLength = length;
                result = waveOutPrepareHeader(device_, &buffer_, sizeof(buffer_));
                if (result == MMSYSERR_NOERROR) {
                    result = waveOutWrite(device_, &buffer_, sizeof(buffer_));
                }
            }
            if (result != MMSYSERR_NOERROR) {
                stop();
            }
            return result;
        } else {
            file.seekg(static_cast<std::streamoff>(padded), std::ios::cur);
        }
        remaining -= padded;
    }
    return WAVERR_BADFORMAT;
}

MMRESULT AudioPlayer::pause() {
    return device_ && !(buffer_.dwFlags & WHDR_DONE) ? waveOutPause(device_) : MMSYSERR_NOERROR;
}

void AudioPlayer::stop() {
    if (device_) {
        waveOutReset(device_);
        if (buffer_.dwFlags & WHDR_PREPARED) {
            waveOutUnprepareHeader(device_, &buffer_, sizeof(buffer_));
        }
        waveOutClose(device_);
        device_ = nullptr;
    }
    buffer_ = {};
    samples_.clear();
}

core::Result<std::shared_ptr<AudioPreview>> decode_audio_preview(
    const sdk::FrostbiteAssetManager& manager, std::span<const char> ebx, std::stop_token stop) {
    const auto chunks = sdk::read_ebx_audio_chunks(ebx);
    if (!chunks) {
        return chunks.status();
    }
    wchar_t executable[32768];
    const auto length = GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
    if (!length || length == std::size(executable)) {
        return core::Status::Error("Could not locate the Studio executable.");
    }
    const auto decoder = std::filesystem::path(std::wstring_view(executable, length)).parent_path() /
                         L"Native" / L"Audio" / L"vgmstream-cli.exe";
    std::error_code error;
    if (!std::filesystem::is_regular_file(decoder, error)) {
        return core::Status::Error("Place vgmstream-cli.exe and its DLLs in Native\\Audio beside Studio.");
    }

    for (const auto& guid : chunks.value()) {
        if (stop.stop_requested()) {
            return core::Status::Error("Audio preview cancelled.");
        }
        auto chunk = manager.read_chunk(guid);
        if (!chunk) {
            continue;
        }
        const auto bytes = find_sps(chunk.value().bytes, stop);
        if (bytes.empty()) {
            continue;
        }
        const auto temporary = std::filesystem::temp_directory_path(error);
        GUID id{};
        wchar_t name[40];
        if (error || FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, static_cast<int>(std::size(name)))) {
            return core::Status::Error("Could not allocate temporary audio files.");
        }
        const auto directory = temporary / name;
        if (!std::filesystem::create_directory(directory, error)) {
            return core::Status::Error("Could not create the temporary audio directory.");
        }
        auto preview = std::make_shared<AudioPreview>();
        preview->directory = directory;
        const auto input = directory / L"preview.sps";
        {
            std::ofstream file(input, std::ios::binary);
            file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            file.close();
            if (!file) {
                return core::Status::Error("Could not write the audio chunk for decoding.");
            }
        }
        auto command = L"\"" + decoder.wstring() + L"\" -i -o \"" + preview->wave().wstring() +
                       L"\" \"" + input.wstring() + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(decoder.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                            nullptr, decoder.parent_path().c_str(), &startup, &process)) {
            return core::Status::Error("Could not start the audio decoder.");
        }
        CloseHandle(process.hThread);
        const auto deadline = GetTickCount64() + 30000;
        DWORD wait;
        do {
            wait = WaitForSingleObject(process.hProcess, 50);
        } while (wait == WAIT_TIMEOUT && !stop.stop_requested() && GetTickCount64() < deadline);
        DWORD exit_code = 1;
        if (wait == WAIT_OBJECT_0) {
            GetExitCodeProcess(process.hProcess, &exit_code);
        } else {
            TerminateProcess(process.hProcess, 1);
            WaitForSingleObject(process.hProcess, 2000);
        }
        CloseHandle(process.hProcess);
        if (stop.stop_requested()) {
            return core::Status::Error("Audio preview cancelled.");
        }
        if (wait == WAIT_TIMEOUT) {
            return core::Status::Error("Audio decoding timed out.");
        }
        const auto size = std::filesystem::file_size(preview->wave(), error);
        if (exit_code == 0 && !error && size > 44) {
            return preview;
        }
    }
    return core::Status::Error("No referenced SPS audio chunk could be decoded.");
}

}  // namespace reskate::studio
