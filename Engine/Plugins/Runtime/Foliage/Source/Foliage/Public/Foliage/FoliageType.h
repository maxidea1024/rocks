#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Types.h>
#include <Collision/BodySettings.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Lights/LightingChannels.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/SceneComponent.h>

namespace rocks {

// 식생 한 종류다(Docs/Design/Foliage 2.1절, 8.3절 — UE UFoliageType). 무엇을 놓는지는 파생이
// 정하고, 여기에는 놓은 것을 어떻게 그리고 부딪히게 하는지가 있다. 레벨에 놓은 인스턴스는 이 에셋을
// 가리키기만 하므로, 에셋을 고치면 이미 놓은 것이 모두 바뀐다. 기본값은 UE 생성자와
// 같다(InstancedFoliage.cpp).
//
// 사용 예:
//   if (auto valid = type.ValidateValues(); !valid) { /* 이 종류를 보이지 않는다 */ }
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_FOLIAGE_API FoliageType : public Asset {
    ROCKS_GENERATED_BODY()

public:
    // 가상 텍스처 칸의 수와 건너뛸 mip 수의 끝이다(PrimitiveComponent와 같다).
    static constexpr usize MaxVirtualTextures = 8;
    static constexpr int32 MaxVirtualTextureCullMips = 7;
    // custom depth stencil 값의 끝이다.
    static constexpr int32 MaxCustomDepthStencilValue = 255;

    // collisionProfileName을 넣다가 할당에 실패하면 이름이 빈다. 그때 ValidateValues가 거부한다.
    explicit FoliageType(Allocator& allocator) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Rendering",
                   Help = "Whether the instances may move. Static instances are the cheapest.")
    ComponentMobility mobility = ComponentMobility::Static;

    // 흐려지기 시작하는 거리와 그리지 않는 거리(cm)다.
    ROCKS_PROPERTY(Edit, Category = "Rendering", Min = 0, Units = "Centimeters",
                   Help = "Distance where instances begin to fade out. Only materials that use the "
                          "per instance fade amount fade.")
    int32 startCullDistance = 0;
    ROCKS_PROPERTY(Edit, Category = "Rendering", Min = 0, Units = "Centimeters",
                   Help = "Distance beyond which instances are not drawn. 0 draws them at any "
                          "distance.")
    int32 endCullDistance = 0;

    ROCKS_PROPERTY(Edit, Category = "Rendering", Help = "Whether the instances cast shadows.")
    bool castShadow = true;
    ROCKS_PROPERTY(Edit, Category = "Rendering", EnableIf = "castShadow",
                   Help = "Cast shadows from lights that are not baked.")
    bool castDynamicShadow = true;
    ROCKS_PROPERTY(Edit, Category = "Rendering", EnableIf = "castShadow",
                   DisplayName = "Contact Shadow", Help = "Cast screen-space contact shadows.")
    bool castContactShadow = true;
    ROCKS_PROPERTY(Edit, Category = "Rendering", EnableIf = "castShadow && castDynamicShadow",
                   DisplayName = "Shadow Two Sided",
                   Help = "Cast shadows from both faces of each triangle. Use it for leaves made "
                          "of single planes.")
    bool castShadowAsTwoSided = false;

    ROCKS_PROPERTY(Edit, Category = "Rendering", Help = "Contribute to dynamic indirect lighting.")
    bool affectDynamicIndirectLighting = true;
    ROCKS_PROPERTY(Edit, Category = "Rendering",
                   Help = "Contribute to distance field lighting and shadows.")
    bool affectDistanceFieldLighting = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering", Help = "Whether the instances receive decals.")
    bool receivesDecals = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering",
                   Help = "Visible in ray tracing effects and in path tracing.")
    bool visibleInRayTracing = true;
    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced, Help = "Visible in reflection captures.")
    bool visibleInReflectionCaptures = true;

    // 끄면 바람처럼 머티리얼이 정점을 옮기는 것을 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Rendering",
                   Help = "Whether materials may move the vertices, for example to sway in the "
                          "wind. Turning it off is faster.")
    bool evaluateWorldPositionOffset = true;
    ROCKS_PROPERTY(Edit, Category = "Rendering", EnableIf = "evaluateWorldPositionOffset", Min = 0,
                   Units = "Centimeters",
                   Help = "Distance beyond which materials no longer move the vertices. 0 always "
                          "moves them.")
    int32 worldPositionOffsetDisableDistance = 0;

    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced,
                   Help = "Lighting channels of the instances.")
    LightingChannels lightingChannels{};
    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced, DisplayName = "Render CustomDepth Pass",
                   Help = "Draw the instances into the custom depth buffer.")
    bool renderCustomDepth = false;
    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced, EnableIf = "renderCustomDepth",
                   Help = "Stencil bits written with custom depth.")
    RendererStencilMask customDepthStencilWriteMask = RendererStencilMask::Default;
    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced, EnableIf = "renderCustomDepth", Min = 0,
                   Max = 255, DisplayName = "CustomDepth Stencil Value",
                   Help = "Stencil value written with custom depth.")
    int32 customDepthStencilValue = 0;
    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced,
                   Help = "Sort order among translucent primitives. Higher values draw later.")
    int32 translucencySortPriority = 0;

    // 컴포넌트의 칸과 같은 타입이라 그대로 옮긴다. soft 참조이지만 이 에셋의 쿠킹 처리기가 늘 함께
    // 쿠킹한다(FoliageTypeCookProcessor).
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", MaxElements = 8,
                   DisplayName = "Draw In Virtual Textures",
                   Help = "Runtime virtual textures the instances draw into. A volume that uses "
                          "the same asset and covers the instances is needed.")
    Array<SoftObjectRef<Object>> virtualTextures;
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", Advanced, Min = 0, Max = 7,
                   DisplayName = "Virtual Texture Skip Mips",
                   Help = "Number of the lowest detail mips the instances are not drawn into.")
    int32 virtualTextureCullMips = 0;
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", DisplayName = "Draw In Main Pass",
                   Help = "Whether instances that draw into virtual textures are also drawn in the "
                          "main pass.")
    VirtualTextureMainPass virtualTextureMainPass = VirtualTextureMainPass::FromVirtualTexture;

    // 충돌이 켜진 종류는 밀도 배율을 따르지 않는다(8.7절).
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Collision Presets",
                   Help = "Collision profile of the instances. Foliage has no collision unless a "
                          "profile that blocks or overlaps is chosen.")
    String collisionProfileName;
    ROCKS_PROPERTY(Edit, Category = "Collision", FlattenStruct)
    BodySettings bodySettings;

    ROCKS_PROPERTY(Edit, Category = "Scalability",
                   Help = "Whether foliage.density_scale removes some of the instances. Use it for "
                          "small foliage that does not matter to the game. Foliage with collision "
                          "is never removed.")
    bool enableDensityScaling = false;
    ROCKS_PROPERTY(Edit, Category = "Scalability",
                   Help = "Whether foliage.cull_distance_scale changes the cull distances.")
    bool enableCullDistanceScaling = false;
    ROCKS_PROPERTY(Edit, Category = "Scalability",
                   Help = "Whether games that turn on foliage.discard_on_load leave out this "
                          "foliage, including its collision.")
    bool enableDiscardOnLoad = false;

    // 모든 값이 쓸 수 있는 범위인지다: 거리는 0 이상이고 끝 거리는 0이거나 시작 거리 이상, 가상
    // 텍스처는 MaxVirtualTextures 이하, stencil 값과 mip 수는 위 상수 안, enum은 아는 값, 충돌
    // 프로필 이름은 비지 않음. 충돌 프로필이 프로젝트에 있는지는 보지 않는다. 오류: 하나라도
    // 어긋나면 InvalidArgument.
    virtual Result<void> ValidateValues() const noexcept;
};

} // namespace rocks
