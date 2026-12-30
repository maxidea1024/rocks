#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>
#include <Meta/Annotations.h>

// subsurface profile 에셋이다(Docs/Design/Renderer 32.6.2·32.6.5절, UE USubsurfaceProfile —
// EN/Classes/Engine/SubsurfaceProfile.h:178). SubsurfaceProfile shading model 머티리얼과 Eye가
// Hard로 참조하고, 렌더러가 profile 표 행과 atlas 행을 만든다. 쿠킹 데이터는 settings
// 그대로다(atlas는 렌더러가 만든다).
namespace rocks {

// 사용 예(머티리얼 노드 속성 — 노드가 이 에셋을 고르면 번역이 머티리얼 profile 표에 모은다):
//   SurfaceSlabProperties::subsurfaceProfile = MaterialAssetReference{profileAssetId}
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_MATERIAL_API SubsurfaceProfile final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SubsurfaceProfile(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // profile 값(UE Settings — ShowOnlyInnerProperties).
    ROCKS_PROPERTY(Edit, Category = "Subsurface Profile", FlattenStruct)
    material::SubsurfaceProfileSettings settings;
};

} // namespace rocks
