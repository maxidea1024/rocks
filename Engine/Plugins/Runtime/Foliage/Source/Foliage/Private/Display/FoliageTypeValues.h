#pragma once

#include <Base/Types.h>
#include <Collision/BodySettings.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/Display/FoliageMeshPiece.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/SoftObjectRef.h>
#include <World/Lights/LightingChannels.h>
#include <World/Primitives/NavigationGeometryExport.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/SceneComponent.h>

namespace rocks {

class AssetManager;
class FoliageInstancedStaticMeshComponent;
class FoliageType;
class FoliageTypeActor;
class FoliageTypeStaticMesh;
class ObjectRegistry;
class World;
struct ObjectAccessContext;

// 타입 에셋을 읽지 못한 까닭이다.
struct FoliageTypeReadFailure {
    ErrorCode error = ErrorCode::None;
    // Warning에 적을 영어 문장이다.
    StringView reason;
};

// 타입 에셋이 있는 곳이다.
struct FoliageTypeOrigin {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    // 쿠킹한 에셋의 관리자다. 편집하는 에셋이면 null이고, 그 패키지의 번호가 곧 에셋의 번호다.
    AssetManager* manager = nullptr;
};

// 식생 타입 에셋의 값을 옮긴 것이다(Docs/Design/Foliage 8.5절). 에셋 객체는 다른 Registry에 있고
// 다시 저장하면 바뀌므로, 만드는 쪽은 이 사본만 읽는다. 같은 에셋을 쓰는 칸들이 나눠 쓰고, 만든 뒤
// 바뀌지 않는다. 각 값의 뜻은 FoliageType을 본다.
struct FoliageTypeValues final : ComponentAssetShared {
    // 준비 통지의 에셋을 읽는다. 실패하면 null이고 failure를 채운다.
    static SharedPtr<FoliageTypeValues> TryRead(const ComponentAssetReady& ready,
                                                FoliageTypeReadFailure& failure) noexcept;
    // origin의 type(FoliageType)을 읽는다. 실패는 위와 같다.
    static SharedPtr<FoliageTypeValues> TryReadObject(const FoliageTypeOrigin& origin,
                                                      ObjectHandle type,
                                                      FoliageTypeReadFailure& failure) noexcept;

    // 보이는 것이 같은지다. 놓는 규칙(밀도 따위)은 여기에 없으므로 보지 않는다.
    bool IsSame(const FoliageTypeValues& other) const noexcept;

    // 이 World의 충돌 프로필로 볼 때 부딪히거나 겹치는지다. 프로필이 표에 없으면 bodySettings의
    // 값을 본다(컴포넌트의 규칙과 같다).
    bool HasCollision(const World& world) const noexcept;

    // 충돌이 없어도 길찾기가 돌아가는지다. 충돌처럼 게임의 결과를 바꾸므로 기다리거나 줄이지
    // 않는다.
    bool IsAlwaysNavigable() const noexcept {
        return navigationGeometryExport == NavigationGeometryExport::Always;
    }

    // foliage.density_scale에 따라 실제로 줄어드는 타입인지다. 게임의 결과를 바꾸는 식생은 서버와
    // 클라이언트가 달라지므로 줄이지 않는다. hasCollision은 HasCollision의 답이다.
    bool ScalesDensity(bool hasCollision) const noexcept {
        return enableDensityScaling && !hasCollision && !IsAlwaysNavigable();
    }

    // 조명 굽기가 이 식생을 빛을 가리는 것으로 굽는지다. 화면과 굽기가 달라질 수 있는 식생(움직임,
    // 줄이기, 로드 때 버리기)은 굽지 않는다. 표시 컴포넌트의 castStaticShadow가 이 값이다. Ignis의
    // 판정(ExtractSavedInstances)과 같아야 한다.
    bool OccludesBakedLight(bool hasCollision) const noexcept {
        return mobility == ComponentMobility::Static && castShadow && castStaticShadow &&
               !ScalesDensity(hasCollision) && !enableDiscardOnLoad;
    }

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
    // 표시 컴포넌트에는 OccludesBakedLight의 답을 쓴다.
    bool castStaticShadow = true;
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
    NavigationGeometryExport navigationGeometryExport = NavigationGeometryExport::WhenCollidable;
    bool enableDensityScaling = false;
    bool enableCullDistanceScaling = false;
    bool enableDiscardOnLoad = false;

private:
    Result<void> CopyFrom(const FoliageType& type) noexcept;
    // type의 값이 바르면 값과 조각을 옮긴다. 실패하면 failure를 채운다.
    void Read(const FoliageTypeOrigin& origin, const FoliageTypeActor& type,
              FoliageTypeReadFailure& failure) noexcept;
    void Read(const FoliageTypeOrigin& origin, const FoliageTypeStaticMesh& type,
              FoliageTypeReadFailure& failure) noexcept;
    template <class Type>
    void ReadShown(const FoliageTypeOrigin& origin, const Type& type,
                   FoliageTypeReadFailure& failure) noexcept;
    Result<void> CopyPieces(const FoliageTypeOrigin& origin,
                            const FoliageTypeStaticMesh& type) noexcept;
    Result<void> CopyPieces(const FoliageTypeOrigin& origin, const FoliageTypeActor& type) noexcept;
    bool HasSamePieces(const FoliageTypeValues& other) const noexcept;
    Result<void> ApplyRendering(FoliageInstancedStaticMeshComponent& component,
                                bool hasCollision) const noexcept;
    Result<void> ApplyCollision(FoliageInstancedStaticMeshComponent& component,
                                bool hasCollision) const noexcept;
};

} // namespace rocks
