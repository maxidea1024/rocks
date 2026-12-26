#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Texture/Texture.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/RenderVisualizerSlot.h>

namespace rocks {

// 절두체 선 표시다(UE UDrawFrustumComponent — Docs/Design/Renderer 39.5e절 RS13d2a). 컴포넌트 +X
// 방향 근·원 사각형과 그 사이 모서리(선 12개)를 렌더 장면이 매 프레임 단순 요소로 싣는다. 각이
// 0보다 크면 원근(가로 각), 0 이하면 직교(폭 = 각이 0이면 1000, 아니면 −각)다. 기본은 게임에서 숨고
// 충돌이 없다. texture는 데이터만이다(UE proxy도 그리지 않는다).
//
// 사용 예:
//   auto frustum = world.AddComponent<DrawFrustumComponent>(camera);
//   world.With<DrawFrustumComponent>(frustum.Value(), [](DrawFrustumComponent& value) noexcept {
//       (void)value.SetFrustumAngle(60.0f);
//       (void)value.SetFrustumEndDistance(500.0f);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Draw Frustum", HiddenInPicker)
class ROCKS_WORLDINTEGRATION_API DrawFrustumComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본값(UE DrawFrustumComponent.cpp:148–153)이다.
    static constexpr Color DefaultFrustumColor = Color(255, 0, 255, 255);
    static constexpr float DefaultFrustumAngle = 90.0f;
    static constexpr float DefaultFrustumAspectRatio = 1.333333f;
    static constexpr float DefaultFrustumStartDistance = 100.0f;
    static constexpr float DefaultFrustumEndDistance = 1000.0f;
    // 각이 0일 때의 직교 폭(cm, UE)이다.
    static constexpr float DefaultOrthoWidth = 1000.0f;
    // 편집한 값의 범위다(180도와 비율 0은 그릴 수 없다).
    static constexpr float MaxFrustumAngle = 179.9f;
    static constexpr float MinFrustumAspectRatio = 0.001f;
    static constexpr const char* FrustumCollisionProfileName = "NoCollision";

    explicit DrawFrustumComponent(Allocator& allocator) noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(FrustumCollisionProfileName);
    }

    bool IsFrustumEnabled() const noexcept {
        return frustumEnabled_;
    }

    void SetFrustumEnabled(bool enabled) noexcept {
        ChangeField(&DrawFrustumComponent::AssignFrustumEnabled, enabled);
    }

    Color FrustumColor() const noexcept {
        return frustumColor_;
    }

    void SetFrustumColor(Color color) noexcept {
        ChangeField(&DrawFrustumComponent::AssignFrustumColor, color);
    }

    // 가로 시야각(도)이다. 0 이하면 직교 폭이다.
    float FrustumAngle() const noexcept {
        return frustumAngle_;
    }

    // 오류: 비유한·180 이상 InvalidArgument.
    Result<void> SetFrustumAngle(float degrees) noexcept;

    float FrustumAspectRatio() const noexcept {
        return frustumAspectRatio_;
    }

    // 가로/세로다. 오류: 0 이하·비유한 InvalidArgument.
    Result<void> SetFrustumAspectRatio(float ratio) noexcept;

    float FrustumStartDistance() const noexcept {
        return frustumStartDistance_;
    }

    float FrustumEndDistance() const noexcept {
        return frustumEndDistance_;
    }

    // 근·원 평면 거리(cm)다. 오류: 비유한·음수 InvalidArgument.
    Result<void> SetFrustumStartDistance(float distance) noexcept;
    Result<void> SetFrustumEndDistance(float distance) noexcept;

    const SoftObjectRef<Texture>& FrustumTexture() const noexcept {
        return texture_;
    }

    // 오류: 복사 할당 실패.
    Result<void> SetFrustumTexture(const SoftObjectRef<Texture>& texture) noexcept;

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "frustumEnabled", Edit, Category = "DrawFrustumComponent",
                   Help = "Draw the frustum.")
    bool frustumEnabled_ = true;
    ROCKS_SETTER(AssignFrustumEnabled, frustumEnabled_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "frustumColor",
                   Edit, Category = "DrawFrustumComponent", Help = "Color of the frustum lines.")
    Color frustumColor_ = DefaultFrustumColor;
    ROCKS_SETTER(AssignFrustumColor, frustumColor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "frustumAngle",
                   Edit, Category = "DrawFrustumComponent", Max = 179.9, Units = "Degrees",
                   Help = "Horizontal field of view. Zero or less draws an orthographic box.")
    float frustumAngle_ = DefaultFrustumAngle;
    ROCKS_SETTER(AssignFrustumAngle, frustumAngle_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "frustumAspectRatio", Edit, Category = "DrawFrustumComponent", Min = 0,
                   Help = "Width divided by height.")
    float frustumAspectRatio_ = DefaultFrustumAspectRatio;
    ROCKS_SETTER(AssignFrustumAspectRatio, frustumAspectRatio_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "frustumStartDist", Edit, Category = "DrawFrustumComponent", Min = 0,
                   Units = "Centimeters", Help = "Distance of the near plane.")
    float frustumStartDistance_ = DefaultFrustumStartDistance;
    ROCKS_SETTER(AssignFrustumStartDistance, frustumStartDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "frustumEndDist", Edit, Category = "DrawFrustumComponent", Min = 0,
                   Units = "Centimeters", Help = "Distance of the far plane.")
    float frustumEndDistance_ = DefaultFrustumEndDistance;
    ROCKS_SETTER(AssignFrustumEndDistance, frustumEndDistance_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Name = "texture", Edit, Category = "DrawFrustumComponent",
        Help = "Texture shown on the frustum by editor tools (not drawn by the renderer).")
    SoftObjectRef<Texture> texture_;
    ROCKS_SETTER(AssignTexture, texture_)

    ROCKS_NATIVE() RenderVisualizerSlot visualizer_;
};

} // namespace rocks
