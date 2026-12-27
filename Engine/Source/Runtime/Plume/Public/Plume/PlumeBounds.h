#pragma once

#include <Base/Types.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 동적 이미터 경계 합의 extent 배수 올림 기본값이다(UE fx.Niagara.EmitterBounds.DynamicSnapValue 0
// — 1 이하면 올리지 않음, Docs/Design/Plume/08-Simulation/08.19-Pu5eSpaceAndBounds.ko.md 8.19.4절).
inline constexpr float PlumeDefaultBoundsDynamicSnap = 0.0f;

// 동적 이미터 경계 합의 extent 배율 기본값이다(UE
// fx.Niagara.EmitterBounds.DynamicExpandMultiplier).
inline constexpr float PlumeDefaultBoundsDynamicExpand = 1.1f;

// 고정 이미터 경계 합의 extent 배율 기본값이다(UE fx.Niagara.EmitterBounds.FixedExpandMultiplier).
inline constexpr float PlumeDefaultBoundsFixedExpand = 1.0f;

// 이미터 고정 경계가 비었을 때의 반 크기(cm)다(UE UNiagaraEmitter::GetDefaultFixedBounds ±100).
inline constexpr double PlumeDefaultEmitterFixedExtent = 100.0;

// 이미터 경계가 모두 무효일 때 시스템 경계 반 크기(cm)다(UE FNiagaraSystemInstance 시스템 경계 ±1).
inline constexpr double PlumeDefaultSystemBoundsExtent = 1.0;

// 축 정렬 경계 상자다(UE FBox 의미 — 8.19.4절). valid가 거짓이면 빈 경계이고 min·max는 쓰지
// 않는다. 합치기·넓히기·옮기기는 UE와 같은 식이다(성분 min·max는 UE FMath::Min·Max의
// `a <= b ? a : b`·`a >= b ? a : b`).
//
// 사용 예:
//   PlumeBounds bounds = PlumeBounds::FromMinMax(Vec3d::Splat(-10.0), Vec3d::Splat(10.0));
//   bounds.Merge(PlumeBounds::FromMinMax(Vec3d::Splat(5.0), Vec3d::Splat(20.0))); // (-10)–(20)
//   const PlumeBounds local = bounds.TransformedBy(worldToLocal);
//
// 수명: 값 타입이다.
struct ROCKS_PLUME_API PlumeBounds {
    Vec3d min = Vec3d::Zero();
    Vec3d max = Vec3d::Zero();
    bool valid = false;

    // 유효한 상자다(검사하지 않는다 — 밖에서 받은 값은 IsWellFormed로 확인한다).
    static PlumeBounds FromMinMax(const Vec3d& minValue, const Vec3d& maxValue) noexcept;

    // 무효이거나, 성분이 모두 유한하고 min ≤ max인 유효 상자다(API·설정이 받는 경계 조건).
    bool IsWellFormed() const noexcept;

    // UE FBox::operator+=(FBox): 둘 다 유효면 성분마다 min·max, 한쪽만 유효면 그쪽이다.
    void Merge(const PlumeBounds& other) noexcept;

    // UE FBox::ExpandBy(W): 유효면 min − amount, max + amount다(무효면 그대로).
    PlumeBounds ExpandedBy(double amount) const noexcept;

    // (min + max) × 0.5·(max − min) × 0.5다(유효일 때만 뜻이 있다).
    Vec3d Center() const noexcept;
    Vec3d Extent() const noexcept;

    // UE FBox::TransformBy(FMatrix): 중심 o·extent e를 행 벡터 규약으로 옮긴다.
    // o' = o.x·m0 + o.y·m1 + o.z·m2 + m3, e' = |e.x·m0| + |e.y·m1| + |e.z·m2|, 결과 o' ∓ e'.
    // 곱과 더하기는 따로 한다(FMA 없음). 무효면 무효다.
    PlumeBounds TransformedBy(const Mat4d& matrix) const noexcept;
};

} // namespace rocks
