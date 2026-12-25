#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// 커브 포트 성분 수 상한이다(Vector4·Color — Docs/Design/Plume/09-DataPorts/
// 09.11-Pu8eCurvePorts.ko.md 9.11.2절).
inline constexpr uint32 PlumeCurveMaxComponents = 4;

// 처음 굽는 LUT 표본 수다(UE CurveLUTDefaultWidth).
inline constexpr uint32 PlumeCurveLutDefaultWidth = 128;

// LUT 최적화 기본 오차 임계값이다(UE DefaultOptimizeThreshold — 전역 CVar는 두지 않는다, PUD274).
inline constexpr float PlumeCurveLutDefaultOptimizeThreshold = 0.01f;

// LUT 굽기 판이다(9.11.6절). 굽기 식이나 TangentCurve::Evaluate의 결과가 바뀌면 올린다(쿠킹된
// LUT가 hash 불일치로 다시 구워진다).
inline constexpr uint32 PlumeCurveLutBakeVersion = 1;

// 커브 포트의 구운 LUT다(UE ShaderLUT와 LUT 칸 넷 — 9.11.2절). values는 표본마다 성분 수만큼
// 이어 붙인다(interleave). 키·설정에서 나오는 유도 데이터이고, sourceHash가 지금 입력의 hash와
// 같을 때만 실행 객체가 그대로 쓴다(9.11.6절).
// - samplesMinusOne: 표본 수 − 1(UE LUTNumSamplesMinusOne — float).
// - sourceHash: 구운 입력(커브·실효 설정·굽기 판)의 hash. 0이면 굽지 않았다.
//
// 사용 예:
//   auto lut = PlumeBakeCurveLut(curves, settings);   // PlumeCurveLutBake.h
//   if (!lut) { return lut.Error(); }
//
// 수명: values는 allocator에서 빌린다.
ROCKS_STRUCT()
struct ROCKS_PLUME_API PlumeCurveLut {
    ROCKS_GENERATED_BODY()

    explicit PlumeCurveLut(Allocator& allocator) noexcept : values(allocator) {
    }

    ROCKS_PROPERTY() Array<float> values;
    ROCKS_PROPERTY() float minTime = 0.0f;
    ROCKS_PROPERTY() float maxTime = 1.0f;
    ROCKS_PROPERTY() float invTimeRange = 1.0f;
    ROCKS_PROPERTY() float samplesMinusOne = 0.0f;
    ROCKS_PROPERTY() uint64 sourceHash = 0;
};

} // namespace rocks
