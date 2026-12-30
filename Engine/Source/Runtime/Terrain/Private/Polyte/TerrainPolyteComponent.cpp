// 지형 묶음의 Polyte 메시와 그 머티리얼(Docs/Design/Terrain 16.7절).
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteActor.generated.h>
#include <Terrain/Polyte/TerrainPolyteActor.h>
#include <Terrain/Polyte/TerrainPolyteCombination.h>
#include <Terrain/Polyte/TerrainPolyteComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteComponent.h>
#include <Terrain/Render/TerrainCombinationSource.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <Terrain/Render/TerrainMaterialParameterValue.h>
#include <World/SceneComponent.generated.h>

#include "../Components/TerrainComponentMaterials.h"
#include "../TerrainLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

namespace rocks {

namespace {

// 메시의 정규 좌표를 weightmap 텍스처의 자리로 옮기는 값이다. weightmap 텍스처 하나가 component
// 하나의 영역이므로(TerrainComponent::ValidateWeightmaps) 옮길 것이 없다. 한 텍스처에 여러 자리를
// 두게 되면 여기서 준다.
constexpr Vec4 PolyteWeightmapUvScaleBias = Vec4(1.0f, 1.0f, 0.0f, 0.0f);

// component 하나의 지금 입력이다. parameters는 proxy 값이 바뀌기 전까지 유효하다.
struct PolyteSectionInput {
    TerrainPolyteCombination combination{TerrainAllocator()};
    SharedPtr<TerrainRenderTexture> heightmap;
    SharedPtr<const TerrainWeightmaps> weightmaps;
    Span<const TerrainMaterialParameterValue> parameters;
    uint64 parameterRevision = 0;
    IntVec2 sectionBase{};
};

Result<void> ReadPolyteSection(World& world, ObjectHandle component,
                               PolyteSectionInput& out) noexcept {
    return world.With<TerrainComponent>(
        component, [&](TerrainComponent& value) noexcept -> Result<void> {
            out.heightmap = value.HeightmapSlot().heightmap;
            out.weightmaps = value.Weightmaps();
            out.sectionBase = value.sectionBase;
            if (!out.heightmap) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            return world.With<TerrainProxy>(
                value.GetOwner(), [&](TerrainProxy& proxy) noexcept -> Result<void> {
                    out.parameters = proxy.MaterialParameterValues();
                    out.parameterRevision = proxy.MaterialParameterRevision();
                    // heightmap과 같이 올린 텍스처의 배치를 쓴다(TerrainWeightmaps.h).
                    TerrainCombinationSource source = TerrainCombinationSource::Of(value, proxy);
                    source.allocations = out.weightmaps ? out.weightmaps->allocations.View()
                                                        : Span<const TerrainWeightmapAllocation>();
                    return out.combination.Build(source, *world.Objects().Names());
                });
        });
}

} // namespace

TerrainPolyteActor::TerrainPolyteActor(Allocator& allocator) noexcept : Actor(allocator) {
}

Result<void> TerrainPolyteActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&TerrainPolyteActor::sceneRoot, [](SceneComponent& root) noexcept {
        root.SetMobility(ComponentMobility::Static);
        return Result<void>::Success();
    });
}

TerrainPolyteComponent::TerrainPolyteComponent(Allocator& allocator) noexcept
    : StaticMeshComponent(allocator) {
    SetUseDefaultCollision(false);
    SetCanEverAffectNavigation(false);
    SetGenerateOverlapEvents(false);
    SetSelectable(false);
    SetAffectDistanceFieldLighting(false);
    SetAffectDynamicIndirectLighting(false);
    // 지형 component와 같게 한다. 메시에만 그리기 거리가 생기면 늘 heightmap으로 그린다(16.6절).
    SetAllowCullDistanceVolume(false);
    // UE처럼 WPO를 끈다(16.5절).
    SetEvaluateWorldPositionOffset(false);
}

Result<bool> TerrainPolyteComponent::UpdateSections(Span<const ObjectHandle> components) noexcept {
    RenderTerrainScene* scene = IsRegistered() ? GetWorld().GetRenderTerrainScene() : nullptr;
    if (scene == nullptr || scene->ConnectionSerial() == 0) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    bool changed = sections_.Size() != components.Size();
    while (sections_.Size() > components.Size()) {
        ReleaseSection(sections_[sections_.Size() - 1]);
        (void)sections_.TryPopBack();
    }

    Result<void> updated = Result<void>::Success();
    while (updated && sections_.Size() < components.Size()) {
        updated = sections_.TryPushBack(TerrainPolyteSection{});
    }

    bool isComplete = true;
    for (usize index = 0; updated && index < components.Size(); ++index) {
        updated = UpdateSection(*scene, components[index], sections_[index], changed);
        isComplete = isComplete && !sections_[index].instance.IsMissing();
    }

    if (changed) {
        MarkRenderStateDirtyIfPresent();
    }

    return updated ? Result<bool>::Success(isComplete) : Result<bool>::Failure(updated.Error());
}

Result<void> TerrainPolyteComponent::UpdateSection(RenderTerrainScene& scene,
                                                   ObjectHandle component,
                                                   TerrainPolyteSection& section,
                                                   bool& changed) noexcept {
    World& world = GetWorld();
    PolyteSectionInput input;
    if (auto read = ReadPolyteSection(world, component, input); !read) {
        return read;
    }

    const uint64 serial = scene.ConnectionSerial();
    const bool isSameCombination = section.heightmap &&
                                   section.instance.source == input.combination.material &&
                                   section.combination.View() == input.combination.layers.View();
    const bool wasMissing = section.instance.IsMissing();
    const bool isSameInput = isSameCombination && section.connectionSerial == serial &&
                             section.heightmap == input.heightmap &&
                             section.weightmaps == input.weightmaps &&
                             section.materialParameterRevision == input.parameterRevision;
    if (isSameInput && !wasMissing) {
        return Result<void>::Success();
    }

    TerrainPolyteSection next;
    next.connectionSerial = serial;
    next.combination = Move(input.combination.layers);
    next.materialParameterRevision = input.parameterRevision;
    if (auto acquired = input.heightmap->Acquire(scene); !acquired) {
        return acquired;
    }

    next.heightmap = Move(input.heightmap);
    if (input.weightmaps) {
        if (auto acquired = terrain::AcquireWeightmaps(scene, serial, *input.weightmaps);
            !acquired) {
            ReleaseSection(next);
            return acquired;
        }

        next.weightmaps = Move(input.weightmaps);
    }

    if (!input.combination.material.IsNull()) {
        const terrain::TerrainMaterialInputs values{
            .weightmaps = next.weightmaps.Get(),
            .heightmap = next.heightmap->RenderTexture(),
            .parameters = input.parameters,
            .weightmapUvScaleBias = PolyteWeightmapUvScaleBias,
        };
        const DerivedAssetRecipeView recipe{TerrainMaterialGeneratorName,
                                            input.combination.material, next.combination.View()};
        ErrorCode missing = ErrorCode::None;
        if (auto made =
                terrain::CreateMaterialInstance(world, recipe, values, next.instance, missing);
            !made) {
            ReleaseSection(next);
            return made;
        }

        if (missing != ErrorCode::None && isSameInput) {
            // 아직 얻지 못했다. 섹션은 그대로다.
            ReleaseSection(next);
            return Result<void>::Success();
        }

        if (missing != ErrorCode::None && !(isSameCombination && wasMissing)) {
            Log::Error(terrain::LogTerrain,
                       "Terrain component at section ({X}, {Y}) keeps its Polyte group drawn as a "
                       "heightmap: the paint layer combination of material {Material} could not be "
                       "made: {Error}",
                       input.sectionBase.x, input.sectionBase.y, next.instance.source,
                       ErrorCodeName(missing));
        }
    }

    // 아직 그려지는 옛 머티리얼과 그 텍스처는 렌더 연결이 잡고 있다.
    ReleaseSection(section);
    section = Move(next);
    changed = true;
    return Result<void>::Success();
}

bool TerrainPolyteComponent::ApplyMaterialParameter(const TerrainMaterialParameterValue& value,
                                                    uint64 previousRevision,
                                                    uint64 revision) noexcept {
    RenderMaterialScene* scene = HasWorld() ? GetWorld().GetRenderMaterialScene() : nullptr;
    if (scene == nullptr) {
        return false;
    }

    bool applied = true;
    for (TerrainPolyteSection& section : sections_) {
        const RuntimeMaterialId material = section.instance.material;
        if (section.materialParameterRevision != previousRevision ||
            (!material.IsNull() && !terrain::SetMaterialParameter(*scene, material, value))) {
            applied = false;
            continue;
        }

        section.materialParameterRevision = revision;
    }

    return applied;
}

void TerrainPolyteComponent::SetTerrainActorLocation(const Vec3d& location) noexcept {
    if (terrainActorLocation_ != location) {
        terrainActorLocation_ = location;
        MarkRenderPrimitiveTransformDirty();
    }
}

SceneMaterialRef TerrainPolyteComponent::RenderMaterial(uint32 slot) const noexcept {
    return slot < sections_.Size() ? SceneMaterialRef(sections_[slot].instance.material)
                                   : SceneMaterialRef{};
}

void TerrainPolyteComponent::OnUnregister() noexcept {
    ReleaseSections();
    StaticMeshComponent::OnUnregister();
}

void TerrainPolyteComponent::ReleaseSection(TerrainPolyteSection& section) noexcept {
    World& world = GetWorld();
    terrain::ReleaseMaterialInstance(world, section.instance);
    RenderTerrainScene* scene = world.GetRenderTerrainScene();
    if (section.weightmaps) {
        terrain::ReleaseWeightmaps(scene, section.connectionSerial, *section.weightmaps);
    }

    if (section.heightmap) {
        section.heightmap->Release(scene, section.connectionSerial);
    }

    section = TerrainPolyteSection{};
}

void TerrainPolyteComponent::ReleaseSections() noexcept {
    for (TerrainPolyteSection& section : sections_) {
        ReleaseSection(section);
    }

    sections_.Clear();
}

} // namespace rocks
