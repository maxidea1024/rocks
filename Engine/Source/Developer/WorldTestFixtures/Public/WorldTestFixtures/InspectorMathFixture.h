#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// Inspector struct 값 칸 fixture다(Docs/Design/RocksStrata 29장 ST6b3a 세부 6): Core 값 타입
// 미러(CoreTypeBindings) 필드 — 실수·정수 벡터, Rotator, quaternion, 선형·바이트 색, 머리 값 칸
// 없는 Transform.
ROCKS_CLASS()
class InspectorMathProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit InspectorMathProbeComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Math") Vec3d offset;
    ROCKS_PROPERTY(Edit, Category = "Math") IntVec2 cell;
    ROCKS_PROPERTY(Edit, Category = "Math") Rotator<double> turn;
    ROCKS_PROPERTY(Edit, Category = "Math") Quatd spin;
    ROCKS_PROPERTY(Edit, Category = "Math") LinearColor glow { 1.0f, 1.0f, 1.0f, 1.0f };
    ROCKS_PROPERTY(Edit, Category = "Math") Color tint { 255, 255, 255, 255 };
    ROCKS_PROPERTY(Edit, Category = "Math") Transform place;
};

} // namespace rocks::world_fixture
