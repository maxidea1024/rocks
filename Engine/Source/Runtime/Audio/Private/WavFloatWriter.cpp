#include <Audio/WavFloatWriter.h>

#include <Base/Endian.h>
#include <Base/NumericLimits.h>

// float32 WAV 쓰기다(Docs/Design/AudioSystem 3.49.4·3.57.44절 f7f — AudioDiagnostics에서 옮김).
namespace rocks::audio {

namespace {

constexpr uint16 WavFloatFormat = 3;
constexpr uint16 WavExtensibleFormat = 0xFFFE;
constexpr uint16 WavBitsPerSample = 32;
constexpr uint32 WavFmtBytes = 18;
constexpr uint32 WavExtensibleFmtBytes = 40;
constexpr uint16 WavExtensibleExtraBytes = 22;
constexpr uint32 WavFactBytes = 4;
constexpr uint32 WavMaxPlainChannels = 2;
// RIFF(12)·fmt 머리(8)·fact(12)·data 머리(8) — fmt 본문을 뺀 머리 칸 byte다.
constexpr usize WavFixedHeaderBytes = 12 + 8 + 12 + 8;
// 머리 칸 안 위치다.
constexpr usize WavRiffSizeAt = 4;
constexpr usize WavFmtAt = 12;
constexpr usize WavFmtBodyAt = 20;
constexpr usize WavExtensionAt = 38;
// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT {00000003-0000-0010-8000-00AA00389B71}의 data1 뒤 12 byte다.
constexpr uint8 WavFloatGuidTail[] = {0x00, 0x00, 0x10, 0x00, 0x80, 0x00,
                                      0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
// 채널 수별 표준 마스크다(Quad 0x33 FL FR BL BR, 5.1 0x60F side, 7.1 0x63F).
constexpr uint32 WavMaskQuad = 0x33;
constexpr uint32 WavMask51 = 0x60F;
constexpr uint32 WavMask71 = 0x63F;
constexpr uint32 WavQuadChannels = 4;
constexpr uint32 Wav51Channels = 6;
constexpr uint32 Wav71Channels = 8;
constexpr uint64 WavMaxSizeField = NumericLimits<uint32>::Max();

void Tag(uint8* at, const char (&text)[5]) noexcept {
    for (usize index = 0; index < 4; ++index) {
        at[index] = static_cast<uint8>(text[index]);
    }
}

} // namespace

uint32 StandardWavChannelMask(uint32 channels) noexcept {
    switch (channels) {
    case WavQuadChannels:
        return WavMaskQuad;
    case Wav51Channels:
        return WavMask51;
    case Wav71Channels:
        return WavMask71;
    default:
        return NoWavChannelMask;
    }
}

usize BuildWavFloatHeader(uint8 (&out)[MaxWavFloatHeaderBytes], uint32 channels, uint32 sampleRate,
                          uint64 frames, uint32 channelMask) noexcept {
    const bool extensible = channels > WavMaxPlainChannels;
    const uint32 fmtBytes = extensible ? WavExtensibleFmtBytes : WavFmtBytes;
    const usize headerBytes = WavFixedHeaderBytes + fmtBytes;
    const uint64 dataBytes = frames * channels * sizeof(float);
    for (uint8& byte : out) {
        byte = 0;
    }

    uint8* header = out;
    Tag(header, "RIFF");
    StoreLittleEndian<uint32>(header + WavRiffSizeAt,
                              static_cast<uint32>(headerBytes - 8 + dataBytes));
    Tag(header + 8, "WAVE");
    Tag(header + WavFmtAt, "fmt ");
    StoreLittleEndian<uint32>(header + WavFmtAt + 4, fmtBytes);
    StoreLittleEndian<uint16>(header + WavFmtBodyAt,
                              extensible ? WavExtensibleFormat : WavFloatFormat);
    StoreLittleEndian<uint16>(header + WavFmtBodyAt + 2, static_cast<uint16>(channels));
    StoreLittleEndian<uint32>(header + WavFmtBodyAt + 4, sampleRate);
    StoreLittleEndian<uint32>(header + WavFmtBodyAt + 8,
                              static_cast<uint32>(sampleRate * channels * sizeof(float)));
    StoreLittleEndian<uint16>(header + WavFmtBodyAt + 12,
                              static_cast<uint16>(channels * sizeof(float)));
    StoreLittleEndian<uint16>(header + WavFmtBodyAt + 14, WavBitsPerSample);
    StoreLittleEndian<uint16>(header + WavFmtBodyAt + 16,
                              extensible ? WavExtensibleExtraBytes : uint16{0});
    usize at = WavExtensionAt;
    if (extensible) {
        StoreLittleEndian<uint16>(header + at, WavBitsPerSample);
        StoreLittleEndian<uint32>(header + at + 2, channelMask);
        StoreLittleEndian<uint32>(header + at + 6, WavFloatFormat);
        for (usize index = 0; index < sizeof(WavFloatGuidTail); ++index) {
            header[at + 10 + index] = WavFloatGuidTail[index];
        }

        at += WavExtensibleExtraBytes;
    }

    Tag(header + at, "fact");
    StoreLittleEndian<uint32>(header + at + 4, WavFactBytes);
    StoreLittleEndian<uint32>(header + at + 8, static_cast<uint32>(frames));
    at += 12;
    Tag(header + at, "data");
    StoreLittleEndian<uint32>(header + at + 4, static_cast<uint32>(dataBytes));
    return headerBytes;
}

WavFloatFileWriter::~WavFloatFileWriter() noexcept {
    (void)Close();
}

Result<void> WavFloatFileWriter::Open(const char* path, uint32 channels, uint32 sampleRate,
                                      uint32 channelMask) noexcept {
    if (open_ || channels == 0 || sampleRate == 0 || path == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!file_.Open(path, platform::FileOpenMode::CreateAlways)) {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    uint8 header[MaxWavFloatHeaderBytes];
    const usize bytes = BuildWavFloatHeader(header, channels, sampleRate, 0, channelMask);
    if (!file_.WriteAll(header, bytes).status) {
        (void)file_.Close();
        return Result<void>::Failure(ErrorCode::IoError);
    }

    channels_ = channels;
    sampleRate_ = sampleRate;
    channelMask_ = channelMask;
    headerBytes_ = bytes;
    frames_ = 0;
    headerFrames_ = 0;
    open_ = true;
    return Result<void>::Success();
}

Result<void> WavFloatFileWriter::Write(Span<const float> interleaved) noexcept {
    if (!open_ || interleaved.Size() % channels_ != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 frames = interleaved.Size() / channels_;
    const uint64 dataBytes = (frames_ + frames) * channels_ * sizeof(float);
    if (dataBytes + headerBytes_ - 8 > WavMaxSizeField) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!file_.WriteAll(interleaved.Data(), interleaved.Size() * sizeof(float)).status) {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    frames_ += frames;
    return Result<void>::Success();
}

Result<void> WavFloatFileWriter::UpdateHeader() noexcept {
    if (!open_ || frames_ == headerFrames_) {
        return Result<void>::Success();
    }

    uint8 header[MaxWavFloatHeaderBytes];
    const usize bytes = BuildWavFloatHeader(header, channels_, sampleRate_, frames_, channelMask_);
    uint64 position = 0;
    const bool written = file_.Seek(0, platform::FileSeekOrigin::Begin, position) &&
                         file_.WriteAll(header, bytes).status &&
                         file_.Seek(0, platform::FileSeekOrigin::End, position);
    if (!written) {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    headerFrames_ = frames_;
    return Result<void>::Success();
}

Result<void> WavFloatFileWriter::Close() noexcept {
    if (!open_) {
        return Result<void>::Success();
    }

    const Result<void> header = UpdateHeader();
    const bool closed = static_cast<bool>(file_.Close());
    open_ = false;
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    return closed ? Result<void>::Success() : Result<void>::Failure(ErrorCode::IoError);
}

Result<void> WriteWavFloatFile(const char* path, Span<const float> samples, uint32 channels,
                               uint32 sampleRate, uint32 channelMask) noexcept {
    WavFloatFileWriter writer;
    if (auto opened = writer.Open(path, channels, sampleRate, channelMask); !opened) {
        return opened;
    }

    if (auto written = writer.Write(samples); !written) {
        (void)writer.Close();
        return written;
    }

    return writer.Close();
}

} // namespace rocks::audio
