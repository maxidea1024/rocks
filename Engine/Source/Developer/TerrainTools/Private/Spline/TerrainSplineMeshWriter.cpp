// spline 메시 컴포넌트에 넣는 값과 그 해시(Docs/Design/Terrain 8.13.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSplineMeshKey.h"
#include "TerrainSplineMeshWriter.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineMeshPlacement.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

namespace {

// 넣는 값이나 넣는 법을 바꾸면 올린다. 그러면 모든 지형의 메시를 한 번 다시 적는다.
constexpr uint32 SplineMeshKeyVersion = 1;

// placement가 가리키는 network의 값이다.
struct SplineMeshSource {
    const SoftObjectRef<StaticMesh>* mesh = nullptr;
    const Array<SoftObjectRef<MaterialBase>>* materials = nullptr;
    const TerrainSplineMeshSettings* settings = nullptr;

    static SplineMeshSource Of(const TerrainSplineNetwork& network,
                               const TerrainSplineMeshPlacement& placement) noexcept {
        SplineMeshSource source;
        if (placement.isPoint) {
            const TerrainSplinePointMesh& point = *network.points[placement.source].mesh;
            source.mesh = &point.mesh;
            source.materials = &point.materialOverrides;
            source.settings = &point.rendering;
            return source;
        }

        const TerrainSplineSegmentMeshes& segment = *network.segments[placement.source].meshes;
        source.mesh = &segment.meshes[placement.entry].mesh;
        source.materials = &segment.meshes[placement.entry].materialOverrides;
        source.settings = &segment.rendering;
        return source;
    }
};

// 전에 있던 override가 더 많으면 남은 슬롯은 비워 메시의 머티리얼로 돌린다. 메시가 가질 수 있는
// 슬롯 수를 넘는 것은 쓰이지 않으므로 넣지 않는다.
Result<void> SplineMeshSetMaterials(StaticMeshComponent& component,
                                    const Array<SoftObjectRef<MaterialBase>>& materials) noexcept {
    const SoftObjectRef<MaterialBase> none(TerrainAllocator());
    const usize wanted = materials.Size() < ComponentMaterialSlotCount
                             ? materials.Size()
                             : usize{ComponentMaterialSlotCount};
    const usize current = component.NumOverrideMaterials();
    const usize count = wanted > current ? wanted : current;
    for (usize index = 0; index < count; ++index) {
        const SoftObjectRef<MaterialBase>& material = index < wanted ? materials[index] : none;
        if (auto set = component.SetMaterial(static_cast<int32>(index), material); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<void> SplineMeshSetRendering(StaticMeshComponent& component,
                                    const TerrainSplineMeshSettings& settings) noexcept {
    component.SetCastShadow(settings.castShadow);
    component.SetHiddenInGame(settings.hiddenInGame);
    component.SetTranslucencySortPriority(settings.translucencySortPriority);
    component.SetRenderCustomDepth(settings.renderCustomDepth);
    // 스크립트가 넣은 범위 밖의 값 하나가 지형 전체의 갱신을 막지 않게 자른다(UE의 setter도
    // stencil을 자른다). 유한하지 않은 거리는 거리 제한 없음이다.
    constexpr int32 MaxStencil = 255;
    const bool hasDistance =
        math::IsFinite(settings.maxDrawDistance) && settings.maxDrawDistance > 0.0f;
    if (auto set =
            component.SetDesiredMaxDrawDistance(hasDistance ? settings.maxDrawDistance : 0.0f);
        !set) {
        return set;
    }

    if (auto set = component.SetCustomDepthStencilWriteMask(settings.customDepthStencilWriteMask);
        !set) {
        return set;
    }

    if (auto set = component.SetCustomDepthStencilValue(
            math::Clamp(settings.customDepthStencilValue, 0, MaxStencil));
        !set) {
        return set;
    }

    return component.UseExternalCollision(settings.collision);
}

Result<void> SplineMeshApplyCommon(World& world, StaticMeshComponent& component,
                                   const SplineMeshSource& source,
                                   const Transform& transform) noexcept {
    component.SetMobility(ComponentMobility::Static);
    // 자리는 Actor의 root에서 잰 것이다. 이미 붙어 있으면 아무것도 하지 않는다.
    auto root = world.With<Actor>(component.GetOwner(),
                                  [](Actor& owner) noexcept { return owner.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    if (auto attached = component.AttachTo(root.Value()); !attached) {
        return attached;
    }

    if (auto set = component.SetRelativeTransform(transform); !set) {
        return set;
    }

    if (auto set = component.SetStaticMesh(*source.mesh); !set) {
        return set;
    }

    if (auto set = SplineMeshSetMaterials(component, *source.materials); !set) {
        return set;
    }

    return SplineMeshSetRendering(component, *source.settings);
}

} // namespace

Transform TerrainSplineMeshWriter::Relative() const noexcept {
    Transform relative = placement_.transform;
    relative.translation -= origin_;
    return relative;
}

ContentHash TerrainSplineMeshWriter::Key() const noexcept {
    const SplineMeshSource source = SplineMeshSource::Of(network_, placement_);
    TerrainSplineMeshKey key;
    key.Add(SplineMeshKeyVersion);
    key.Add(placement_.isPoint);
    key.Add(Relative());
    if (!placement_.isPoint) {
        key.Add(placement_.curve);
        key.Add(placement_.forwardAxis);
    }

    key.Add(*source.mesh);
    key.Add(static_cast<uint64>(source.materials->Size()));
    for (const SoftObjectRef<MaterialBase>& material : *source.materials) {
        key.Add(material);
    }

    key.Add(*source.settings);
    return key.Finish();
}

Result<void> TerrainSplineMeshWriter::Apply(World& world, ObjectHandle component) const noexcept {
    const SplineMeshSource source = SplineMeshSource::Of(network_, placement_);
    if (placement_.isPoint) {
        return world.With<StaticMeshComponent>(component, [&](StaticMeshComponent& mesh) noexcept {
            return SplineMeshApplyCommon(world, mesh, source, Relative());
        });
    }

    return world.With<SplineMeshComponent>(
        component, [&](SplineMeshComponent& mesh) noexcept -> Result<void> {
            // 곡선은 값만 바꾸고 끝에 한 번 반영한다.
            if (auto set = mesh.SetSpline(placement_.curve, SplineMeshUpdate::Later); !set) {
                return set;
            }

            mesh.SetForwardAxis(placement_.forwardAxis, SplineMeshUpdate::Later);
            auto applied = SplineMeshApplyCommon(world, mesh, source, Relative());
            mesh.UpdateMesh();
            return applied;
        });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
