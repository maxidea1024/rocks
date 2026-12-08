#pragma once

#include <AudioAssets/WaveTableBankTypes.h>
#include <AudioAssets/WaveTableFileSource.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <CurveAssets/FloatCurveSource.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

// WaveTable bank entry 하나다(Docs/Design/AudioSystem 3.57.47절 f10b — UE 5.8 FWaveTableBankEntry·
// FWaveTableTransform 대응). 표 하나를 만드는 설정이다: 곡선(Linear–SCurve), 곡선 에셋(Shared),
// 인라인 곡선(Custom), 원본 소리(File). 표는 bank가 이 설정으로 만들고(에디터) 쿠킹이 굽는다.
//
// 참조 struct다(ObjectRef — Hard): bank의 entries(StructRefArray, EditorOnly) 원소로만 둔다.
namespace rocks {

ROCKS_STRUCT()
struct WaveTableBankEntry {
    ROCKS_GENERATED_BODY()

    explicit WaveTableBankEntry(Allocator& allocator) noexcept
        : custom(allocator), file(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Entry")
    WaveTableEntryCurve curve = WaveTableEntryCurve::Linear;
    // Exp·ExpInverse·Log 계수다([0.1, 10] — UE Scalar).
    ROCKS_PROPERTY(Edit, Category = "Entry", Min = 0.1, Max = 10,
                   ShowIf = "curve == WaveTableEntryCurve::Exp || curve == "
                            "WaveTableEntryCurve::ExpInverse || curve == WaveTableEntryCurve::Log")
    float scalar = 2.5f;
    // Custom 곡선이다(x·y 정규화 영역 — 키 없는 인라인 곡선은 (0, 0)·(1, 1), UE RefreshWaveTables).
    // 곡선 에셋 참조를 두면 그 곡선을 쓴다(FloatCurveSource 규칙).
    ROCKS_PROPERTY(Edit, Category = "Entry", ShowIf = "curve == WaveTableEntryCurve::Custom")
    FloatCurveSource custom;
    // Shared 곡선 에셋이다(Build 의존 — 쿠킹이 곡선을 굽는다, UE CacheCurve). 없으면 표 만들기가
    // InvalidArgument다(UE는 경사를 남긴다).
    ROCKS_PROPERTY(Edit, Category = "Entry", ShowIf = "curve == WaveTableEntryCurve::Shared")
    ObjectRef<FloatCurveAsset> shared;
    // FixedSampleRate 곡선 entry의 길이(초, ≥ 0.001)다.
    ROCKS_PROPERTY(Edit, Category = "Entry", Min = 0.001, Units = "Seconds",
                   ShowIf = "curve != WaveTableEntryCurve::File")
    float duration = 1.0f;
    // 표의 표본 형식이다(곡선·File 모두 — UE SourceData BitDepth).
    ROCKS_PROPERTY(Edit, Category = "Entry", DisplayName = "Bit Depth")
    WaveTableEntryBitDepth bitDepth = WaveTableEntryBitDepth::Pcm16;
    // File 원본과 처리 설정이다.
    ROCKS_PROPERTY(Edit, Category = "Entry", ShowIf = "curve == WaveTableEntryCurve::File")
    WaveTableFileSource file;
};

} // namespace rocks
