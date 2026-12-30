#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// WaveTable bank 설정 enum이다(Docs/Design/AudioSystem 3.57.47절 f10b — UE 5.8 WaveTable 플러그인
// EWaveTableSamplingMode·EWaveTableResolution·EWaveTableCurve·EWaveTableBitDepth 대응). 값은 Audio
// 모듈 계산 enum(audio::WaveTableSampleMode·WaveTableResolution·WaveTableCurve·WaveTableBitDepth)과
// 같은 순서·값이다(WaveTableBank.cpp가 static_assert로 지킨다).
namespace rocks {

// bank 표본 방식이다(UE EWaveTableSamplingMode).
ROCKS_ENUM()
enum class WaveTableBankSampleMode : uint8 {
    // entry 표본 수를 해상도로 정한다(재생 표본률은 장치 표본률).
    FixedResolution = 0,
    // entry 표본 수를 bank 표본률 × 길이로 정한다.
    FixedSampleRate = 1
};

// bank 해상도다(UE EWaveTableResolution — 값은 2의 지수, Maximum은 가장 긴 File 원본 구간과 4096 중
// 큰 쪽이다. UE 숨김 None은 두지 않는다).
ROCKS_ENUM()
enum class WaveTableBankResolution : uint8 {
    R8 = 3,
    R16 = 4,
    R32 = 5,
    R64 = 6,
    R128 = 7,
    R256 = 8,
    R512 = 9,
    R1024 = 10,
    R2048 = 11,
    R4096 = 12,
    Maximum = 13
};

// entry 곡선이다(UE EWaveTableCurve와 같은 순서).
ROCKS_ENUM()
enum class WaveTableEntryCurve : uint8 {
    Linear = 0,
    LinearInverse = 1,
    Exp = 2,
    ExpInverse = 3,
    Log = 4,
    Sin = 5,
    SinFull = 6,
    SCurve = 7,
    // 곡선 에셋(FloatCurveAsset)이다 — 쿠킹이 굽고 실행 참조는 남기지 않는다.
    Shared = 8,
    // entry 안 인라인 곡선이다.
    Custom = 9,
    // 원본 소리다.
    File = 10
};

// entry 표의 표본 형식이다(UE EWaveTableBitDepth — 기본 PCM16).
ROCKS_ENUM()
enum class WaveTableEntryBitDepth : uint8 {
    Pcm16 = 0,
    Float = 1
};

// bank entry 수 상한이다(3.57.47절 — UE는 상한이 없다).
inline constexpr uint32 MaxWaveTableBankEntries = 256;

// FixedSampleRate bank 표본률 기본값이다(UE 48000).
inline constexpr uint32 DefaultWaveTableBankSampleRate = 48000;

// FixedSampleRate 곡선 entry 길이 하한(초)이다(UE ClampMin 0.001).
inline constexpr float MinWaveTableEntryDuration = 0.001f;

} // namespace rocks
