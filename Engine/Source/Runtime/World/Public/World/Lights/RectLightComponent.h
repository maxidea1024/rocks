#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Vector2.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Lights/LightUnits.h>
#include <World/Lights/LightComponentBase.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LocalLightComponent.h>

namespace rocks {

// 사각 면 광원이다(UE URectLightComponent — Docs/Design/EngineRuntime 24.2.2절). 면은 Component의
// +X 쪽을 비춘다. barn door(차광판)는 면 가장자리의 판이다.
// 데이터만 있다: 렌더 장면 등록(RS1·RS3) 전에는 아무것도 비추지 않는다(24.1절).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Rect Light", Category = "Lights")
class ROCKS_WORLD_API RectLightComponent : public LocalLightComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본 면 크기(cm, UE 64)와 허용 범위(UE PostEditChange 1 이상·ClampMax 100000)다.
    static constexpr float DefaultSourceSize = 64.0f;
    static constexpr float MinSourceSize = 1.0f;
    static constexpr float MaxSourceSize = 100000.0f;
    // barn door 최대 각(도, UE GetRectLightBarnDoorMaxAngle 88 — 기본값이기도 하다)과 기본 길이(cm,
    // 20)다.
    static constexpr float MaxBarnDoorAngle = 88.0f;
    static constexpr float DefaultBarnDoorLength = 20.0f;
    // barn door 길이 하한(cm, UE SetBarnDoorLength의 Max(0.1) — RectLightComponent.cpp:160)이다.
    static constexpr float MinBarnDoorLength = 0.1f;
    // 광원 함수 원근 투영 각 상한(도, UE LightFunctionConeAngle ClampMax 89)이다.
    static constexpr float MaxLightFunctionConeAngle = 89.0f;

    explicit RectLightComponent(Allocator& allocator) noexcept
        : LocalLightComponent(allocator), sourceTexture_(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절).
    AssetId EditorSprite() const noexcept override;
#endif

    // 단위별 배율이다(UE RectLightComponent.cpp:181 — Nits는 면적 W·H, Lumens는 1e4/π).
    float BrightnessFromIntensity(float intensity) const noexcept override;

    float SourceWidth() const noexcept {
        return sourceWidth_;
    }

    // 오류: [MinSourceSize, MaxSourceSize] 밖·비유한, Mobility. 높이도 같다.
    Result<void> SetSourceWidth(float width) noexcept;

    float SourceHeight() const noexcept {
        return sourceHeight_;
    }

    Result<void> SetSourceHeight(float height) noexcept;

    float BarnDoorAngle() const noexcept {
        return barnDoorAngle_;
    }

    // 오류: [0, MaxBarnDoorAngle] 밖·비유한, Mobility(UE는 clamp — Rocks setter는 거부한다).
    Result<void> SetBarnDoorAngle(float degrees) noexcept;

    float BarnDoorLength() const noexcept {
        return barnDoorLength_;
    }

    // 오류: MinBarnDoorLength 미만·비유한, Mobility(UE는 clamp — Rocks setter는 거부한다).
    Result<void> SetBarnDoorLength(float length) noexcept;

    // 광원 함수 원근 투영의 원뿔 각(도)이다(UE LightFunctionConeAngle — 0이면 직교 투영, 기본 0,
    // Renderer 32.14.7절 RS9e4).
    float LightFunctionConeAngle() const noexcept {
        return lightFunctionConeAngle_;
    }

    // 오류: [0, MaxLightFunctionConeAngle] 밖·비유한, Mobility.
    Result<void> SetLightFunctionConeAngle(float degrees) noexcept;

    // 면이 내는 빛의 texture다(UE SourceTexture — Texture2D 참조, 없으면 null). 렌더 장면이 Ready
    // Texture2D만 쓰고(Renderer 32.14.5절 RS9e2c — rect light atlas), 아니면 Warning 한 번 뒤
    // texture 없이 그린다. GLES 형식은 texture를 쓰지 않는다(UE 모바일과 같다).
    //   SoftObjectRef<Object> pattern(allocator);
    //   (void)pattern.TryAssign(...);
    //   (void)rect.SetSourceTexture(pattern);
    const SoftObjectRef<Object>& SourceTexture() const noexcept {
        return sourceTexture_;
    }

    // 오류: 참조 검사 실패, Mobility(UE SetSourceTexture — 같은 값이면 아무것도 하지 않는다).
    Result<void> SetSourceTexture(const SoftObjectRef<Object>& texture) noexcept;

    // texture UV 배율·offset이다(UE SourceTextureScale·SourceTextureOffset — 면 UV × 배율 + offset,
    // 기본 (1, 1)·(0, 0)).
    Vec2 SourceTextureScale() const noexcept {
        return sourceTextureScale_;
    }

    // 오류: 성분이 [0, 1] 밖·비유한, Mobility(UE는 clamp — Rocks setter는 거부한다). offset도 같다.
    Result<void> SetSourceTextureScale(Vec2 scale) noexcept;

    Vec2 SourceTextureOffset() const noexcept {
        return sourceTextureOffset_;
    }

    Result<void> SetSourceTextureOffset(Vec2 offset) noexcept;

private:
#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "sourceWidth", Edit,
                   Category = "Light", Min = 1, Max = 100000, SliderMax = 1000,
                   Units = "Centimeters")
    float sourceWidth_ = DefaultSourceSize;
    ROCKS_SETTER(AssignSourceWidth, sourceWidth_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "sourceHeight", Edit,
                   Category = "Light", Min = 1, Max = 100000, SliderMax = 1000,
                   Units = "Centimeters")
    float sourceHeight_ = DefaultSourceSize;
    ROCKS_SETTER(AssignSourceHeight, sourceHeight_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "barnDoorAngle", Edit,
                   Category = "Light", Min = 0, Max = 88, Units = "Degrees",
                   Help = "Angle of the barn doors around the light.")
    float barnDoorAngle_ = MaxBarnDoorAngle;
    ROCKS_SETTER(AssignBarnDoorAngle, barnDoorAngle_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "barnDoorLength", Edit,
                   Category = "Light", Min = 0.1, Units = "Centimeters",
                   Help = "Length of the barn doors.")
    float barnDoorLength_ = DefaultBarnDoorLength;
    ROCKS_SETTER(AssignBarnDoorLength, barnDoorLength_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "sourceTexture", Edit,
                   Category = "Light",
                   Help = "Texture that modulates the light emitted by the rect.")
    SoftObjectRef<Object> sourceTexture_;
    ROCKS_SETTER(AssignSourceTexture, sourceTexture_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "sourceTextureScale",
                   Edit, Advanced, Category = "Light",
                   Help = "Scale applied to the source texture coordinates.")
    Vec2 sourceTextureScale_{1.0f, 1.0f};
    ROCKS_SETTER(AssignSourceTextureScale, sourceTextureScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "sourceTextureOffset",
                   Edit, Advanced, Category = "Light",
                   Help = "Offset applied to the source texture coordinates.")
    Vec2 sourceTextureOffset_{0.0f, 0.0f};
    ROCKS_SETTER(AssignSourceTextureOffset, sourceTextureOffset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "lightFunctionConeAngle", Edit, Category = "Light Function", Min = 0,
                   Max = 89,
                   Help = "Cone angle of the perspective light function projection. Zero uses "
                          "an orthographic projection.")
    float lightFunctionConeAngle_ = 0.0f;
    ROCKS_SETTER(AssignLightFunctionConeAngle, lightFunctionConeAngle_)
};

} // namespace rocks
