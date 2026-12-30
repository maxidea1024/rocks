#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>

namespace rocks::editor {

// 벡터 모양 struct의 성분 수다(0이면 벡터 모양이 아니다 — UE FMathStructCustomization 125 × 성분
// 수, Docs/Design/RocksStrata 29장 ST6b3a·ST6d2c1).
inline uint32 InspectorVectorComponentCount(TypeId type) noexcept {
    if (type == GeneratedType<Vec2>::Id() || type == GeneratedType<Vec2d>::Id() ||
        type == GeneratedType<IntVec2>::Id()) {
        return 2;
    }

    if (type == GeneratedType<Vec3>::Id() || type == GeneratedType<Vec3d>::Id() ||
        type == GeneratedType<IntVec3>::Id() || type == GeneratedType<Rotator<float>>::Id() ||
        type == GeneratedType<Rotator<double>>::Id()) {
        return 3;
    }

    if (type == GeneratedType<Vec4>::Id() || type == GeneratedType<Vec4d>::Id() ||
        type == GeneratedType<Quat>::Id() || type == GeneratedType<Quatd>::Id()) {
        return 4;
    }

    return 0;
}

// Rotator struct(Rotator<float>·Rotator<double>)인지다.
inline bool IsInspectorRotatorType(TypeId type) noexcept {
    return type == GeneratedType<Rotator<float>>::Id() ||
           type == GeneratedType<Rotator<double>>::Id();
}

// quaternion struct(Quat·Quatd)인지다(행은 Euler로 보인다 — 29장 ST6b3a 세부 4).
inline bool IsInspectorQuaternionType(TypeId type) noexcept {
    return type == GeneratedType<Quat>::Id() || type == GeneratedType<Quatd>::Id();
}

} // namespace rocks::editor
