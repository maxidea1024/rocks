#include "SourceAudioImport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Audio/AudioFormat.h>
#include <Core/Assert.h>
#include <Platform/Memory.h>

// 사운드 원본 임포트 공용 단계다(Docs/Design/AudioSystem 3.36.3·3.50.5절 —
// SoundClip·ImpulseResponse 임포터).
namespace rocks::audio_import {

namespace {

// Ogg page 머리(27 byte) 뒤 segment 표 길이 칸과 식별 header다(RFC 3533, RFC 7845, Vorbis I 4.2).
constexpr usize OggPageHeaderBytes = 27;
constexpr usize OggSegmentCountOffset = 26;
constexpr uint8 OggCapturePattern[] = {'O', 'g', 'g', 'S'};
constexpr uint8 OpusHeadMagic[] = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd'};
constexpr uint8 VorbisIdentificationMagic[] = {0x01, 'v', 'o', 'r', 'b', 'i', 's'};

char LowerAscii(char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

// path의 마지막 '.' 뒤 확장자가 extension(소문자)과 같은지다.
bool HasExtension(StringView path, StringView extension) noexcept {
    usize dot = path.ByteCount();
    for (usize index = path.ByteCount(); index > 0; --index) {
        const char at = path.Data()[index - 1];
        if (at == '.') {
            dot = index - 1;
            break;
        }

        if (at == '/' || at == '\\') {
            return false;
        }
    }

    if (dot == path.ByteCount() || path.ByteCount() - dot - 1 != extension.ByteCount()) {
        return false;
    }

    for (usize index = 0; index < extension.ByteCount(); ++index) {
        if (LowerAscii(path.Data()[dot + 1 + index]) != extension.Data()[index]) {
            return false;
        }
    }

    return true;
}

bool StartsWith(Span<const uint8> bytes, usize offset, Span<const uint8> magic) noexcept {
    return offset <= bytes.Size() && bytes.Size() - offset >= magic.Size() &&
           platform::MemoryCompare(bytes.Data() + offset, magic.Data(), magic.Size()) == 0;
}

// 첫 Ogg page 본문의 식별 header로 Opus·Vorbis를 가린다(Opus를 .ogg로 저장한 파일이 흔하다). Ogg가
// 아니거나 page가 잘렸으면 손상, page는 온전한데 다른 codec(Ogg FLAC 등)이면 미지원이다.
SourceKind SniffOgg(Span<const uint8> bytes) noexcept {
    if (!StartsWith(bytes, 0, Span<const uint8>(OggCapturePattern)) ||
        bytes.Size() <= OggSegmentCountOffset) {
        return SourceKind::CorruptOgg;
    }

    const usize body = OggPageHeaderBytes + bytes[OggSegmentCountOffset];
    if (body > bytes.Size()) {
        return SourceKind::CorruptOgg;
    }

    if (StartsWith(bytes, body, Span<const uint8>(OpusHeadMagic))) {
        return SourceKind::Opus;
    }

    if (StartsWith(bytes, body, Span<const uint8>(VorbisIdentificationMagic))) {
        return SourceKind::Vorbis;
    }

    return SourceKind::Unknown;
}

// WAVE 채널 마스크 bit 순서의 위치다(bit 0 FL … — Microsoft KSAUDIO 스피커 bit, 3.50.5절). Rocks
// 위치가 없는 bit(앞 중앙 옆·뒤 중앙·높이)는 None이다.
constexpr audio::AudioChannel ImportMaskPositions[] = {
    audio::AudioChannel::FrontLeft,   audio::AudioChannel::FrontRight,
    audio::AudioChannel::FrontCenter, audio::AudioChannel::LowFrequency,
    audio::AudioChannel::BackLeft,    audio::AudioChannel::BackRight,
    audio::AudioChannel::None,        audio::AudioChannel::None,
    audio::AudioChannel::None,        audio::AudioChannel::SideLeft,
    audio::AudioChannel::SideRight};
constexpr uint32 ImportMaskBits = 32;

// 채널 수의 표준 마스크다(WAV·FLAC 기본 순서 — 4: FL FR BL BR, 6: 5.1 back, 8: 7.1).
constexpr uint32 ImportMaskMono = 0x4;
constexpr uint32 ImportMaskStereo = 0x3;
constexpr uint32 ImportMaskQuad = 0x33;
constexpr uint32 ImportMask51 = 0x3F;
constexpr uint32 ImportMask71 = 0x63F;

uint32 StandardImportMask(uint32 channels) noexcept {
    switch (channels) {
    case 1:
        return ImportMaskMono;
    case 2:
        return ImportMaskStereo;
    case 4:
        return ImportMaskQuad;
    case 6:
        return ImportMask51;
    case 8:
        return ImportMask71;
    default:
        return 0;
    }
}

uint32 PopCount(uint32 value) noexcept {
    uint32 count = 0;
    for (; value != 0; value &= value - 1) {
        ++count;
    }

    return count;
}

// 마스크로 order[clip 칸] = 파일 칸을 채운다. 배치에 들어가지 않는 위치가 있으면 false다.
bool OrderFromMask(uint32 mask, uint32 channels, audio::ChannelLayout layout,
                   uint32 (&order)[audio::MaxClipChannels]) noexcept {
    bool claimed[audio::MaxClipChannels] = {};
    uint32 fileChannel = 0;
    for (uint32 bit = 0; bit < ImportMaskBits && fileChannel < channels; ++bit) {
        if (((mask >> bit) & 1u) == 0) {
            continue;
        }

        audio::AudioChannel position =
            bit < sizeof(ImportMaskPositions) / sizeof(ImportMaskPositions[0])
                ? ImportMaskPositions[bit]
                : audio::AudioChannel::None;
        if (position == audio::AudioChannel::BackLeft &&
            !audio::HasChannel(layout, audio::AudioChannel::BackLeft)) {
            position = audio::AudioChannel::SideLeft;
        } else if (position == audio::AudioChannel::BackRight &&
                   !audio::HasChannel(layout, audio::AudioChannel::BackRight)) {
            position = audio::AudioChannel::SideRight;
        }

        const uint32 slot = audio::ChannelIndexOf(layout, position);
        if (position == audio::AudioChannel::None || slot >= channels || claimed[slot]) {
            return false;
        }

        claimed[slot] = true;
        order[slot] = fileChannel;
        ++fileChannel;
    }

    return fileChannel == channels;
}

} // namespace

// 파일 채널 순서를 clip 배치(내부 순서 — 3.50.2절)로 바꾸는 표 order[clip 칸] = 파일 칸을 만든다
// (3.50.5절). WAV는 마스크(없거나 채널 수와 다르면 표준 마스크), FLAC은 표준 마스크, Vorbis·
// Opus는 디코더가 이미 내부 순서다. 5.1·Quad의 BL·BR은 SL·SR 칸에 넣는다. 마스크 위치가 배치에
// 들어가지 않으면(앞 중앙 옆·뒤 중앙·높이 등) 표준 마스크 순서로 받는다.
ImportOrderResult ImportChannelOrder(SourceKind kind, const audio::DecodedSourceAudio& decoded,
                                     uint32 (&order)[audio::MaxClipChannels]) noexcept {
    const uint32 channels = decoded.ChannelCount();
    audio::ChannelLayout layout = audio::ChannelLayout::Mono;
    if (!audio::ClipLayoutForChannels(channels, layout)) {
        return ImportOrderResult::Unsupported;
    }

    for (uint32 index = 0; index < channels; ++index) {
        order[index] = index;
    }

    if (channels <= 2 || (kind != SourceKind::Wav && kind != SourceKind::Flac)) {
        return ImportOrderResult::Ordered;
    }

    const uint32 fileMask = kind == SourceKind::Wav ? decoded.ChannelMask() : 0;
    const uint32 standard = StandardImportMask(channels);
    const uint32 mask = fileMask == 0 || PopCount(fileMask) != channels ? standard : fileMask;
    if (OrderFromMask(mask, channels, layout, order)) {
        return ImportOrderResult::Ordered;
    }

    // 표준 마스크는 늘 배치에 들어간다.
    const bool ordered = OrderFromMask(standard, channels, layout, order);
    ROCKS_ASSERT(ordered);
    (void)ordered;
    return ImportOrderResult::StandardFallback;
}

SourceKind ChooseSourceKind(StringView path, Span<const uint8> bytes) noexcept {
    if (HasExtension(path, "wav")) {
        return SourceKind::Wav;
    }

    if (HasExtension(path, "aif") || HasExtension(path, "aiff")) {
        return SourceKind::Aiff;
    }

    if (HasExtension(path, "flac")) {
        return SourceKind::Flac;
    }

    if (HasExtension(path, "mp3")) {
        return SourceKind::Mp3;
    }

    if (HasExtension(path, "ogg") || HasExtension(path, "opus")) {
        return SniffOgg(bytes);
    }

    return SourceKind::Unknown;
}

Result<void> DecodeSourceKind(SourceKind kind, Span<const uint8> bytes,
                              audio::DecodedSourceAudio& out) noexcept {
    switch (kind) {
    case SourceKind::Wav:
        return audio::DecodeWav(bytes, out);
    case SourceKind::Aiff:
        return audio::DecodeAiff(bytes, out);
    case SourceKind::Flac:
        return audio::DecodeFlac(bytes, out);
    case SourceKind::Vorbis:
        return audio::DecodeVorbis(bytes, out);
    case SourceKind::Opus:
        return audio::DecodeOpus(bytes, out);
    case SourceKind::Mp3:
        return audio::DecodeMp3(bytes, out);
    case SourceKind::Unknown:
    case SourceKind::CorruptOgg:
        break;
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> DecodeImportSource(AssetImportContext& context, const AssetImportSource& source,
                                audio::DecodedSourceAudio& decoded, SourceKind& kind) noexcept {
    kind = ChooseSourceKind(source.path, source.bytes);
    if (kind == SourceKind::Unknown) {
        return context.Fail(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported,
                            0);
    }

    if (kind == SourceKind::CorruptOgg) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, 0);
    }

    // 디코더 오류 → 진단(3.36.3절): 형식 미지원은 UnsupportedSourceFormat, 할당 실패는 그대로,
    // 나머지 (손상·잘림·상한 초과)는 InvalidSource다.
    if (auto result = DecodeSourceKind(kind, source.bytes, decoded); !result) {
        if (result.Error() == ErrorCode::OutOfMemory) {
            return result;
        }

        if (result.Error() == ErrorCode::Unsupported) {
            return context.Fail(AssetDiagnosticCode::UnsupportedSourceFormat,
                                ErrorCode::Unsupported, 0);
        }

        return context.Fail(AssetDiagnosticCode::InvalidSource, result.Error(), 0);
    }

    return Result<void>::Success();
}

} // namespace rocks::audio_import
