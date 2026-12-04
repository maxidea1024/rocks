#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Audio/AudioMixerTypes.h>
#include <AudioTools/SourceAudio.h>

// 사운드 원본 임포트 공용 단계다(Docs/Design/AudioSystem 3.36.3·3.50.5·3.56.4절). SoundClip
// 임포터와 ImpulseResponse 임포터가 같이 쓴다: 확장자·Ogg 식별 header로 디코더 고르기, 디코드와
// 진단 대응, 파일 채널 순서 → clip 배치.
namespace rocks::audio_import {

enum class SourceKind : uint8 {
    Unknown,
    // Ogg가 아니거나 첫 page가 잘렸다(손상 — InvalidSource).
    CorruptOgg,
    Wav,
    Aiff,
    Flac,
    Vorbis,
    Opus,
    Mp3
};

enum class ImportOrderResult : uint8 {
    // 마스크(또는 표준 순서)대로 바꿨다.
    Ordered,
    // 파일 마스크에 배치에 없는 위치가 있어 표준 순서로 받았다(경고 — 3.50.5절).
    StandardFallback,
    // 채널 수가 1·2·4·6·8이 아니다.
    Unsupported
};

// 경로 확장자(ogg·opus는 첫 page 식별 header)로 원본 종류를 고른다.
SourceKind ChooseSourceKind(StringView path, Span<const uint8> bytes) noexcept;

// 종류의 디코더로 푼다(Unknown·CorruptOgg는 Unsupported).
Result<void> DecodeSourceKind(SourceKind kind, Span<const uint8> bytes,
                              audio::DecodedSourceAudio& out) noexcept;

// 파일 채널 순서를 clip 배치로 바꾸는 표 order[clip 칸] = 파일 칸을 만든다(3.50.5절).
ImportOrderResult ImportChannelOrder(SourceKind kind, const audio::DecodedSourceAudio& decoded,
                                     uint32 (&order)[audio::MaxClipChannels]) noexcept;

// 원본 하나를 골라 디코드하고 오류를 진단으로 바꾼다(3.36.3절): 모르는 형식
// UnsupportedSourceFormat, 손상 Ogg·디코드 손상·잘림·상한 초과 InvalidSource, 형식 미지원
// UnsupportedSourceFormat, 할당 실패는 그대로. 성공하면 kind에 고른 종류를 둔다.
Result<void> DecodeImportSource(AssetImportContext& context, const AssetImportSource& source,
                                audio::DecodedSourceAudio& decoded, SourceKind& kind) noexcept;

} // namespace rocks::audio_import
