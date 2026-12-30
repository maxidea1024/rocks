#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Platform/File.h>

// float32 WAV 쓰기다(Docs/Design/AudioSystem 3.49.4·3.57.44절 f7f — audio.capture와 SoundGraph Wave
// Writer가 함께 쓴다). 2채널 이하는 fmt 18 byte(형식 3 IEEE float·cbSize 0), 그 위는
// WAVE_FORMAT_EXTENSIBLE fmt 40 byte(subformat IEEE float·채널 마스크)이고 둘 다 fact(frame 수)와
// data가 뒤따른다. 크기 칸(RIFF·fact·data)은 UpdateHeader·Close 때 고친다 — 이어 쓰는 중에도
// UpdateHeader 뒤의 파일은 그대로 읽을 수 있는 WAV다.
//
// 사용 예(이어 쓰기):
//   audio::WavFloatFileWriter writer;
//   if (writer.Open("Saved/AudioCaptures/Output_1.wav", 2, 48000)) {
//       (void)writer.Write(interleaved);      // frame × 채널 표본
//       (void)writer.UpdateHeader();          // 묶음마다
//       (void)writer.Close();                 // 헤더 갱신 뒤 닫음
//   }
//
// 오류: 채널 0·sampleRate 0·이미 열림 InvalidArgument, 파일 열기·쓰기·위치 이동 실패 IoError,
// data가 32비트 크기 칸을 넘음 CapacityExceeded(그 Write는 아무것도 쓰지 않는다). 스레드: 한 객체는
// 한 스레드에서만 쓴다(파일 IO — AudioRT 금지).
namespace rocks::audio {

// 머리 칸 최대 byte 수(확장 fmt — 12 RIFF + 48 fmt + 12 fact + 8 data)다.
inline constexpr usize MaxWavFloatHeaderBytes = 80;
// 채널 마스크 없음(확장 fmt의 dwChannelMask 0 — 위치 없는 채널)이다.
inline constexpr uint32 NoWavChannelMask = 0;

// 채널 수의 표준 스피커 마스크다(4 Quad 0x33·6 5.1 side 0x60F·8 7.1 0x63F, 그 밖 0). 7.1은 표준
// 순서(FL FR FC LFE BL BR SL SR)를 가정한다.
ROCKS_AUDIO_API uint32 StandardWavChannelMask(uint32 channels) noexcept;

// channels·sampleRate·frames의 머리 칸을 out에 쓰고 byte 수를 돌려준다(2채널 이하 58, 그 위 80).
// channelMask는 확장 fmt에서만 쓴다.
ROCKS_AUDIO_API usize BuildWavFloatHeader(uint8 (&out)[MaxWavFloatHeaderBytes], uint32 channels,
                                          uint32 sampleRate, uint64 frames,
                                          uint32 channelMask) noexcept;

class ROCKS_AUDIO_API WavFloatFileWriter final {
public:
    WavFloatFileWriter() noexcept = default;
    // 열려 있으면 Close한다(실패는 무시 — 결과가 필요하면 먼저 Close를 부른다).
    ~WavFloatFileWriter() noexcept;
    WavFloatFileWriter(const WavFloatFileWriter&) = delete;
    WavFloatFileWriter& operator=(const WavFloatFileWriter&) = delete;

    // path를 새로 만들어(있으면 덮어쓴다) frame 0의 머리 칸을 쓴다.
    Result<void> Open(const char* path, uint32 channels, uint32 sampleRate,
                      uint32 channelMask = NoWavChannelMask) noexcept;
    // 채널 교차 표본을 덧붙인다(크기는 채널 수의 배수 — 아니면 InvalidArgument).
    Result<void> Write(Span<const float> interleaved) noexcept;
    // 크기 칸을 지금 frame 수로 고친다(바뀐 것이 없으면 아무것도 하지 않는다).
    Result<void> UpdateHeader() noexcept;
    // 헤더를 고치고 닫는다. 열려 있지 않으면 성공이다.
    Result<void> Close() noexcept;

    bool IsOpen() const noexcept {
        return open_;
    }

    uint64 Frames() const noexcept {
        return frames_;
    }

private:
    platform::File file_;
    uint32 channels_ = 0;
    uint32 sampleRate_ = 0;
    uint32 channelMask_ = NoWavChannelMask;
    usize headerBytes_ = 0;
    uint64 frames_ = 0;
    uint64 headerFrames_ = 0;
    bool open_ = false;
};

// samples(채널 교차)를 path에 한 번에 쓴다(Open·Write·Close).
ROCKS_AUDIO_API Result<void> WriteWavFloatFile(const char* path, Span<const float> samples,
                                               uint32 channels, uint32 sampleRate,
                                               uint32 channelMask) noexcept;

} // namespace rocks::audio
