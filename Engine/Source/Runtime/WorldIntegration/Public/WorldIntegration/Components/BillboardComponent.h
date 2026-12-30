#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Texture/Texture.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/RenderVisualizerSlot.h>

namespace rocks {

// 카메라를 보는 텍스처 sprite 표시다(UE UBillboardComponent — Docs/Design/Renderer 39.5e절
// RS13d2b). 렌더 장면이 sprite 텍스처를 연결의 텍스처 사용자로 잡고, Ready가 되면 매 프레임 단순
// 요소 sprite(world 반 크기 = 최대 축 scale × 0.25 × UL·VL 텍셀, masked)로 싣는다. 기본은 게임에서
// 숨고 충돌이 없으며 scale은 절대 값이다. 기본 sprite는 없다(UE 기본 S_Actor는 에디터 자원 — Rocks
// 엔진 콘텐츠에 아직 없다).
//
// 사용 예:
//   auto icon = world.AddComponent<BillboardComponent>(actor);
//   world.With<BillboardComponent>(icon.Value(), [&](BillboardComponent& value) noexcept {
//       SoftObjectRef<Texture> sprite(allocator);
//       (void)sprite.TryAssign(iconAsset, {});
//       (void)value.SetSprite(sprite);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Billboard", Category = "Rendering")
class ROCKS_WORLDINTEGRATION_API BillboardComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본값(UE BillboardComponent.cpp:282–288, BillboardConstants::DefaultScreenSize)이다.
    static constexpr float DefaultScreenSize = 0.0025f;
    // 편집한 값의 하한이다(0이면 그릴 것이 없다).
    static constexpr float MinScreenSize = 0.0001f;
    static constexpr float DefaultOpacityMaskReference = 0.5f;
    // world 반 크기 = 최대 축 scale × 이 배율 × 텍셀 수다(UE SpriteScale 1 × 0.25).
    static constexpr double SpriteTexelScale = 0.25;
    static constexpr const char* BillboardCollisionProfileName = "NoCollision";

    explicit BillboardComponent(Allocator& allocator) noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(BillboardCollisionProfileName);
    }

    const SoftObjectRef<Texture>& Sprite() const noexcept {
        return sprite_;
    }

    // 오류: 잘못된 참조(Validate), 복사 할당 실패.
    Result<void> SetSprite(const SoftObjectRef<Texture>& sprite) noexcept;

    // 텍스처 안 사각형(텍셀)이다. ul·vl이 0이면 텍스처 크기다(UE U·UL·V·VL).
    float U() const noexcept {
        return u_;
    }

    float Ul() const noexcept {
        return ul_;
    }

    float V() const noexcept {
        return v_;
    }

    float Vl() const noexcept {
        return vl_;
    }

    // 오류: 비유한·음수 InvalidArgument.
    Result<void> SetUv(float u, float ul, float v, float vl) noexcept;

    bool IsScreenSizeScaled() const noexcept {
        return screenSizeScaled_;
    }

    void SetScreenSizeScaled(bool scaled) noexcept {
        ChangeField(&BillboardComponent::AssignScreenSizeScaled, scaled);
    }

    float ScreenSize() const noexcept {
        return screenSize_;
    }

    // 오류: 0 이하·비유한 InvalidArgument.
    Result<void> SetScreenSize(float size) noexcept;

    float OpacityMaskReference() const noexcept {
        return opacityMaskReference_;
    }

    // masked 기준값이다(UE OpacityMaskRefVal). 오류: [0, 1] 밖·비유한 InvalidArgument.
    Result<void> SetOpacityMaskReference(float reference) noexcept;

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "sprite", Edit,
                   Category = "Sprite", Help = "Texture drawn as a camera facing sprite.")
    SoftObjectRef<Texture> sprite_;
    ROCKS_SETTER(AssignSprite, sprite_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "isScreenSizeScaled", Edit, Category = "Sprite",
                   Help = "Shrink the sprite with distance from the camera.")
    bool screenSizeScaled_ = false;
    ROCKS_SETTER(AssignScreenSizeScaled, screenSizeScaled_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "screenSize",
                   Edit, Category = "Sprite", Min = 0, EnableIf = "isScreenSizeScaled",
                   Help = "Screen size factor below which the sprite is scaled down.")
    float screenSize_ = DefaultScreenSize;
    ROCKS_SETTER(AssignScreenSize, screenSize_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "u", Edit,
                   Category = "Sprite", Min = 0, Help = "Left of the texture rectangle in texels.")
    float u_ = 0.0f;
    ROCKS_SETTER(AssignU, u_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "ul", Edit,
                   Category = "Sprite", Min = 0,
                   Help = "Width of the texture rectangle in texels. Zero uses the texture width.")
    float ul_ = 0.0f;
    ROCKS_SETTER(AssignUl, ul_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "v", Edit,
                   Category = "Sprite", Min = 0, Help = "Top of the texture rectangle in texels.")
    float v_ = 0.0f;
    ROCKS_SETTER(AssignV, v_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "vl", Edit,
        Category = "Sprite", Min = 0,
        Help = "Height of the texture rectangle in texels. Zero uses the texture height.")
    float vl_ = 0.0f;
    ROCKS_SETTER(AssignVl, vl_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "opacityMaskRefVal", Edit, Category = "Sprite", Min = 0, Max = 1,
                   Help = "Texels with alpha below this value are not drawn.")
    float opacityMaskReference_ = DefaultOpacityMaskReference;
    ROCKS_SETTER(AssignOpacityMaskReference, opacityMaskReference_)

    ROCKS_NATIVE() RenderVisualizerSlot visualizer_;
};

} // namespace rocks
