// JoltPhysicsScene의 여러 소스가 함께 쓰는 함수다.
#pragma once

#include "JoltBodyBuild.h"
#include "PhysicsLog.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Atomics.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Constraints/ContactConstraintManager.h>
// clang-format on

namespace rocks::physics {

// 도/s → rad/s 배율이다.
inline constexpr double RadiansPerDegree = math::Pi<double> / 180.0;

// 두 값의 결합이다(UE EFrictionCombineMode — 7.1.15절).
inline float CombineValues(CombineMode mode, float a, float b) noexcept {
    switch (mode) {
    case CombineMode::Min:
        return a < b ? a : b;
    case CombineMode::Multiply:
        return a * b;
    case CombineMode::Max:
        return a < b ? b : a;
    case CombineMode::Average:
        break;
    }

    return 0.5f * (a + b);
}

// Jolt 결합 함수(상태 없는 함수 포인터 — 장면마다 넣는다)다: 마찰·반발 × 결합 방식.
template <bool Friction, CombineMode Mode>
float CombineBodies(const JPH::Body& a, const JPH::SubShapeID&, const JPH::Body& b,
                    const JPH::SubShapeID&) {
    return Friction ? CombineValues(Mode, a.GetFriction(), b.GetFriction())
                    : CombineValues(Mode, a.GetRestitution(), b.GetRestitution());
}

template <bool Friction>
JPH::ContactConstraintManager::CombineFunction CombineFunctionOf(CombineMode mode) noexcept {
    switch (mode) {
    case CombineMode::Min:
        return &CombineBodies<Friction, CombineMode::Min>;
    case CombineMode::Multiply:
        return &CombineBodies<Friction, CombineMode::Multiply>;
    case CombineMode::Max:
        return &CombineBodies<Friction, CombineMode::Max>;
    case CombineMode::Average:
        break;
    }

    return &CombineBodies<Friction, CombineMode::Average>;
}

// 접촉한 하위 형상의 부분 번호다(표지가 없으면 루트 0).
inline uint32 ContactPart(const JPH::Body& body, const JPH::SubShapeID& subShape) noexcept {
    ElementTag tag;
    return UnpackElementUserData(ElementUserDataAt(*body.GetShape(), subShape), tag) ? tag.part : 0;
}

// 쿠킹 삼각형만 있는 메시 원소(원천 삼각형 없음)가 슬롯 없이 구워졌으면(쓰는 슬롯이 32개 초과 —
// 7.1.32절 PH7b2b 한계) 모든 삼각형이 부분 재질이다. 슬롯 표가 있으면 조용히 넘기지 않고 알린다.
inline void
WarnCookedTrianglesWithoutSlots(Span<const BodyShapeElement> geometry,
                                const SharedPtr<const TriangleMaterialTable>& table) noexcept {
    if (!table) {
        return;
    }

    for (const BodyShapeElement& element : geometry) {
        if (element.kind == BodyGeometryKind::TriangleMesh && element.cooked &&
            !element.triangles && element.cooked->materialSlots.IsEmpty()) {
            // 같은 원인이 메시 인스턴스마다 반복되므로 프로세스에서 처음 한 번만 남긴다.
            static uint32 reported = 0;
            if (platform::AtomicExchange(&reported, 1u) == 0) {
                Log::Warning(LogPhysics,
                             "Cooked triangle mesh collision has no per-triangle material slots; "
                             "all of its triangles use the body part material (reported once)");
            }

            return;
        }
    }
}

inline SharedPtr<TriangleMeshData>
FirstDeformableSource(Span<const BodyShapeElement> elements) noexcept {
    for (const BodyShapeElement& element : elements) {
        if (element.deformable && element.triangles) {
            return element.triangles;
        }
    }

    return {};
}

} // namespace rocks::physics
