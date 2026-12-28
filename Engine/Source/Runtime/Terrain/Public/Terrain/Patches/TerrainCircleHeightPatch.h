#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Terrain/Patches/TerrainPatchComponent.h>

namespace rocks {

// 원 안의 땅을 컴포넌트의 높이로 평평하게 하는 패치다(Docs/Design/Terrain 15.5절 — UE
// ULandscapeCircleHeightPatch). 건물이나 바위 아래의 바닥을 다질 때 쓴다. 원 밖에서는 falloff에
// 걸쳐 원래 땅으로 돌아간다. editVisibility면 높이 대신 원 안에 구멍을 낸다.
//
// 사용 예:
//   world.With<TerrainCircleHeightPatch>(patch, [](TerrainCircleHeightPatch& circle) noexcept {
//       (void)circle.SetRadius(800.0f);
//       (void)circle.SetFalloff(400.0f);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(EditorOnly, DisplayName = "Terrain Circle Height Patch")
class ROCKS_TERRAIN_API TerrainCircleHeightPatch final : public TerrainPatchComponent {
    ROCKS_GENERATED_BODY()

public:
    static constexpr float DefaultRadius = 500.0f;
    static constexpr float DefaultFalloff = 500.0f;

    explicit TerrainCircleHeightPatch(Allocator& allocator) noexcept;

    // 평평한 원의 반지름이다(cm). 컴포넌트의 world scale X를 곱해 쓴다.
    float Radius() const noexcept {
        return radius_;
    }

    // 원 밖에서 원래 땅으로 돌아가는 거리다(cm). radius와 같은 배율이다.
    float Falloff() const noexcept {
        return falloff_;
    }

    bool EditsVisibility() const noexcept {
        return editVisibility_;
    }

    bool IsRadiusExclusive() const noexcept {
        return exclusiveRadius_;
    }

    // 값 바꾸기다. 같은 값이면 아무 일도 하지 않는다. 오류: 음수이거나 유한하지 않은 길이는
    // InvalidArgument, 필드 통지의 오류.
    Result<void> SetRadius(float radius) noexcept;
    Result<void> SetFalloff(float falloff) noexcept;
    Result<void> SetEditsVisibility(bool editVisibility) noexcept;
    Result<void> SetRadiusExclusive(bool exclusive) noexcept;

    const TerrainCircleHeightPatch* AsCircle() const noexcept override {
        return this;
    }

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "radius", Edit,
                   Category = "Settings", Min = 0, Units = "Centimeters",
                   Help = "Radius of the flat circle.")
    float radius_ = DefaultRadius;
    ROCKS_SETTER(AssignRadius, radius_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "falloff", Edit,
                   Category = "Settings", Min = 0, Units = "Centimeters",
                   Help = "Distance outside of the circle across which the terrain returns to its "
                          "own height.")
    float falloff_ = DefaultFalloff;
    ROCKS_SETTER(AssignFalloff, falloff_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "editVisibility", Edit,
                   Category = "Settings", DisplayName = "Edit Visibility",
                   Help = "If true, the patch makes a hole in the terrain instead of changing its "
                          "height.")
    bool editVisibility_ = false;
    ROCKS_SETTER(AssignEditVisibility, editVisibility_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "exclusiveRadius", Edit,
                   Advanced, Category = "Settings", DisplayName = "Exclusive Radius",
                   Help = "When true, only the vertices inside of the circle are flat. If false, "
                          "the radius is expanded slightly so that the neighboring vertices are "
                          "also included and the whole circle is able to lie flat.")
    bool exclusiveRadius_ = false;
    ROCKS_SETTER(AssignExclusiveRadius, exclusiveRadius_)
};

} // namespace rocks
