#pragma once

#include <Base/Types.h>
#include <Collision/BodySettings.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/FoliageAllocator.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>
#include <World/Lights/LightingChannels.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/SceneComponent.h>

namespace rocks {

class FoliageInstancedStaticMeshComponent;
class FoliageType;
class FoliageTypeActor;
class FoliageTypeStaticMesh;
class World;

// 타입 에셋을 읽지 못한 까닭이다.
struct FoliageTypeReadFailure {
    ErrorCode error = ErrorCode::None;
    // Warning에 적을 영어 문장이다.
    StringView reason;
};

// 식생마다 놓는 메시 하나다. 정적 메시 타입은 하나이고 변환도 하나(항등)다.
struct FoliageMeshPiece {
    SoftObjectRef<StaticMesh> mesh{FoliageAllocator()};
    Array<SoftObjectRef<MaterialBase>> overrideMaterials{FoliageAllocator()};
    // 식생의 원점에 대한 변환이다. 비어 있지 않다.
    Array<Transform> transforms{FoliageAllocator()};
    // transforms에 항등이 아닌 것이 있을 수 있다. 정적 메시 타입은 늘 false다.
    bool hasOffsets = false;
};

// 식생 타입 에셋의 값을 옮긴 것이다(Docs/Design/Foliage 8.5절). 에셋 객체는 다른 Registry에 있고
// 다시 저장하면 바뀌므로, 만드는 쪽은 이 사본만 읽는다. 같은 에셋을 쓰는 칸들이 나눠 쓰고, 만든 뒤
// 바뀌지 않는다. 각 값의 뜻은 FoliageType을 본다.
struct FoliageTypeValues final : ComponentAssetShared {
    // 준비 통지의 에셋을 읽는다. 실패하면 null이고 failure를 채운다.
    static SharedPtr<FoliageTypeValues> TryRead(const ComponentAssetReady& ready,
                                                FoliageTypeReadFailure& failure) noexcept;

    // 이 World의 충돌 프로필로 볼 때 부딪히거나 겹치는지다. 프로필이 표에 없으면 bodySettings의
    // 값을 본다(컴포넌트의 규칙과 같다).
    bool HasCollision(const World& world) const noexcept;

    // foliage.cull_distance_scale을 곱한 거리다(cm). 0(자르지 않음)이 아니던 거리는 0이 되지
    // 않는다.
    int32 ScaledStartCullDistance(float scale) const noexcept;
    int32 ScaledEndCullDistance(float scale) const noexcept;

    // pieces의 piece 번을 보일 새 컴포넌트에 값을 넣는다. 등록하기 전에 부른다. hasCollision은
    // HasCollision의 답이다. 오류: 컴포넌트 setter의 오류.
    Result<void> Apply(FoliageInstancedStaticMeshComponent& component, usize piece,
                       bool hasCollision, float cullDistanceScale) const noexcept;

    // 식생 하나를 인스턴스 하나로 보이는지다.
    bool ShowsOneInstance() const noexcept {
        return pieces.Size() == 1 && pieces[0].transforms.Size() == 1;
    }

    // Actor를 놓는 타입(FoliageTypeActor::PlacesActors)인지다. 그러면 아래 값은 쓰지 않는다.
    bool placesActors = false;
    // 비어 있지 않다.
    Array<FoliageMeshPiece> pieces{FoliageAllocator()};
    ComponentMobility mobility = ComponentMobility::Static;
    int32 startCullDistance = 0;
    int32 endCullDistance = 0;
    bool castShadow = true;
    bool castDynamicShadow = true;
    bool castContactShadow = true;
    bool castShadowAsTwoSided = false;
    bool affectDynamicIndirectLighting = true;
    bool affectDistanceFieldLighting = false;
    bool receivesDecals = false;
    bool visibleInRayTracing = true;
    bool visibleInReflectionCaptures = true;
    bool evaluateWorldPositionOffset = true;
    int32 worldPositionOffsetDisableDistance = 0;
    LightingChannels lightingChannels{};
    bool renderCustomDepth = false;
    RendererStencilMask customDepthStencilWriteMask = RendererStencilMask::Default;
    int32 customDepthStencilValue = 0;
    int32 translucencySortPriority = 0;
    Array<SoftObjectRef<Object>> virtualTextures{FoliageAllocator()};
    int32 virtualTextureCullMips = 0;
    VirtualTextureMainPass virtualTextureMainPass = VirtualTextureMainPass::FromVirtualTexture;
    String collisionProfileName{FoliageAllocator()};
    BodySettings bodySettings{FoliageAllocator()};
    bool enableDensityScaling = false;
    bool enableCullDistanceScaling = false;
    bool enableDiscardOnLoad = false;

private:
    Result<void> CopyFrom(const FoliageType& type) noexcept;
    Result<void> CopyPiece(const ComponentAssetReady& ready,
                           const FoliageTypeStaticMesh& type) noexcept;
    Result<void> CopyPieces(const ComponentAssetReady& ready,
                            const FoliageTypeActor& type) noexcept;
    Result<void> ApplyRendering(FoliageInstancedStaticMeshComponent& component) const noexcept;
    Result<void> ApplyCollision(FoliageInstancedStaticMeshComponent& component,
                                bool hasCollision) const noexcept;
};

} // namespace rocks
