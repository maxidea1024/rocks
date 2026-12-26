#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Plume/PlumeCurveLut.h>
#include <Plume/PlumeCurveLutSettings.h>

namespace rocks {

struct TangentCurve;

// 커브 성분(1–PlumeCurveMaxComponents개)과 설정에서 LUT를 굽는다(UE UpdateLUT의 LUT 부분 —
// Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.3절). 시간 범위(UpdateTimeRanges)
// → BuildLUT(128) → 최적화(성분 1–3은 스칼라 오차 판, 4는 UE 벡터 판 — PUD278) → samplesMinusOne,
// useLut 거짓이면 0 LUT. 식은 UE와 같은 연산 차례·float 정밀도이고 평가는 TangentCurve::Evaluate다
// (UE 비트 — PUD273). sourceHash도 채운다(PlumeCurveLutSourceHash).
//
// 사용 예:
//   const TangentCurve* curves[] = {&port.curve};
//   auto lut = PlumeBakeCurveLut(curves, port.LutSettings());
//
// 오류: 성분 수가 0이거나 상한 초과·null 성분이면 InvalidArgument, 할당 실패. 돌려준 LUT의 값
// 배열은 Plume 모듈 allocator에서 빌린다.
ROCKS_PLUME_API Result<PlumeCurveLut>
PlumeBakeCurveLut(Span<const TangentCurve* const> curves,
                  const PlumeCurveLutSettings& settings) noexcept;

// LUT 한 성분의 표본이다(UE SampleCurveInternal<true> — 9.11.4절). components는 LUT의 성분 수,
// component는 0부터다. NaN 입력은 마지막 표본, ±Inf는 양 끝이다(UE Clamp 그대로).
// 전제: PlumeCurveLutUsable이 참인 LUT(색인이 범위 안). 아니면 결과가 정해지지 않는다.
//
// 사용 예:
//   const float value = PlumeSampleCurveLut(lut, 4, 2, normalizedAge);   // 파랑
ROCKS_PLUME_API float PlumeSampleCurveLut(const PlumeCurveLut& lut, uint32 components,
                                          uint32 component, float x) noexcept;

// 굽기 입력의 hash다(9.11.6절 — 굽기 판·성분 수·성분마다 기본값·외삽·키 아홉 칸·실효 설정,
// float은 비트 그대로, 원값 FNV-1a 64 — Core Fnv1a64). 쿠킹 결과에 남아 비교되는 값이라 알고리즘이
// 고정이다. 0은 1로 바꾼다(0은 "굽지 않음").
//
// 사용 예:
//   auto hash = PlumeCurveLutSourceHash(curves, port.LutSettings());
//   const bool fresh = hash && port.lut.sourceHash == hash.Value();
//
// 오류: 성분 인자 오류 InvalidArgument, 할당 실패(임시 byte 줄).
ROCKS_PLUME_API Result<uint64>
PlumeCurveLutSourceHash(Span<const TangentCurve* const> curves,
                        const PlumeCurveLutSettings& settings) noexcept;

// 저장 LUT를 그대로 쓸 수 있는가(9.11.6절): sourceHash == hash, samplesMinusOne이 유한한 0–127
// 정수, values 수 == components × (samplesMinusOne + 1). 거짓이면 다시 굽는다.
//
// 사용 예:
//   if (!PlumeCurveLutUsable(port.lut, count, hash.Value())) { /* PlumeBakeCurveLut */ }
ROCKS_PLUME_API bool PlumeCurveLutUsable(const PlumeCurveLut& lut, uint32 components,
                                         uint64 hash) noexcept;

} // namespace rocks
