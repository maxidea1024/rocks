// 가상 텍스처를 쓰는 객체의 문제를 찾는 일(Docs/Design/VirtualTexture 9.1.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ComponentMeasure.h"
#include "VirtualTextureEditorAllocator.h"
#include "VirtualTextureStatus.h"
#include "VolumePainterSearches.h"
#include "VolumePrimitives.h"
#include "VolumeTerrain.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Object/ObjectAccessContext.h>
#include <Object/SoftObjectRef.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <World/Actor.generated.h>
#include <World/EntityRef.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>

namespace rocks::editor {

namespace {

using Issue = VirtualTextureStatusIssue;
using Problem = VirtualTextureStatusProblem;

// 지형의 끝이 볼륨의 끝과 같을 때의 반올림 오차(cm)다.
constexpr double TerrainCoverError = 0.01;

Result<void> AddIssue(Array<Issue>& out, Problem problem,
                      uint32 element = Issue::NoElement) noexcept {
    return out.TryPushBack(Issue{.problem = problem, .element = element});
}

// terrain의 네 구석이 volume의 X와 Y 안에 있는지다. 높이는 보지 않는다.
bool CoversTerrain(const render::RuntimeVirtualTextureSpace& volume,
                   const VolumeTerrain& terrain) noexcept {
    for (uint32 corner = 0; corner < 4; ++corner) {
        const IntVec2 vertex(terrain.firstVertex.x + ((corner & 1u) != 0 ? terrain.quadCount.x : 0),
                             terrain.firstVertex.y +
                                 ((corner & 2u) != 0 ? terrain.quadCount.y : 0));
        const Vec3d local =
            volume.ToLocal(terrain.frame.TransformPoint(Vec3d(vertex.x, vertex.y, 0.0)));
        if (local.x < -TerrainCoverError || local.y < -TerrainCoverError ||
            local.x > volume.size.x + TerrainCoverError ||
            local.y > volume.size.y + TerrainCoverError) {
            return false;
        }
    }

    return true;
}

// 렌더러가 used의 에셋에 어느 볼륨을 쓰든 물체를 숨기는지다.
bool HidesInEveryChoice(const VirtualTextureVolumeList& volumes,
                        const VirtualTextureVolumeFacts& used) noexcept {
    for (const VirtualTextureVolumeFacts& volume : volumes.All()) {
        if (volume.texture == used.texture && !volume.hidesPrimitives &&
            VirtualTextureVolumeList::MayBeUsed(volume, &used)) {
            return false;
        }
    }

    return true;
}

} // namespace

// 가상 텍스처에 그리는 것 하나다. 지형은 component 모두가 하나다.
struct VirtualTextureStatus::Drawer {
    Drawer() noexcept
        : textures(VirtualTextureEditorAllocator()), bounds(VirtualTextureEditorAllocator()),
          materials(VirtualTextureEditorAllocator()) {
    }

    Result<void> SetTextures(Span<const SoftObjectRef<Object>> list) noexcept {
        for (const SoftObjectRef<Object>& texture : list) {
            if (auto pushed = textures.TryPushBack(texture.asset); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddMaterial(const SceneMaterialRef& material) noexcept {
        return materials.Contains(material) ? Result<void>::Success()
                                            : materials.TryPushBack(material);
    }

    Array<AssetId> textures;
    VirtualTextureMainPass mainPass = VirtualTextureMainPass::Always;
    bool canDraw = false;
    // 장면이 mainPass를 읽는 종류인지다. 메시와 지형뿐이다(8.2절).
    bool usesMainPass = false;
    Array<ComponentBounds> bounds;
    // 비어 있으면 무엇으로 그리는지 모른다. null인 것은 엔진 기본 머티리얼이다.
    Array<SceneMaterialRef> materials;
};

Result<void> VirtualTextureStatus::Begin() noexcept {
    isSearching_ = false;
    painters_.BeginRound();
    return volumes_.Read(world_, packages_);
}

Result<void> VirtualTextureStatus::Check(ObjectHandle target, Array<Issue>& out) noexcept {
    if (const VirtualTextureVolumeFacts* const volume = volumes_.Find(target)) {
        return CheckVolume(*volume, out);
    }

    ObjectAccessScope scope(world_.Access());
    auto isPrimitive = IsWorldObjectOf(world_, target, ObjectTypeIdOf<PrimitiveComponent>());
    auto isTerrain = IsWorldObjectOf(world_, target, ObjectTypeIdOf<TerrainProxy>());
    if (!isPrimitive || !isTerrain) {
        return Result<void>::Failure(!isPrimitive ? isPrimitive.Error() : isTerrain.Error());
    }

    if (!isPrimitive.Value() && !isTerrain.Value()) {
        return Result<void>::Success();
    }

    Drawer drawer;
    auto read = isPrimitive.Value() ? ReadPrimitive(target, drawer) : ReadTerrain(target, drawer);
    return read ? CheckDrawer(drawer, out) : Move(read);
}

bool VirtualTextureStatus::IsUnsaved(AssetId texture) const noexcept {
    const EditorPackageInfo* const info = packages_.Find(texture);
    return info != nullptr && info->unsaved;
}

Result<void> VirtualTextureStatus::CheckVolume(const VirtualTextureVolumeFacts& volume,
                                               Array<Issue>& out) noexcept {
    if (volume.texture.IsNull()) {
        return AddIssue(out, Problem::VolumeHasNoTexture);
    }

    if (IsUnsaved(volume.texture)) {
        if (auto added = AddIssue(out, Problem::VolumeTextureUnsaved); !added) {
            return added;
        }
    }

    const Vec3d& scale = volume.world.scale;
    if (!(scale.x > 0.0 && scale.y > 0.0 && scale.z > 0.0)) {
        return AddIssue(out, Problem::VolumeScale);
    }

    if (auto fitted = CheckTerrainFit(volume, out); !fitted) {
        return fitted;
    }

    if (!volume.isUsable) {
        return Result<void>::Success();
    }

    if (!VirtualTextureVolumeList::MayBeUsed(volume, volumes_.FindUsed(volume.texture))) {
        return AddIssue(out, Problem::VolumeReplaced);
    }

    const VolumePainterQuery query{
        volume.texture, volume.world,
        queries_.levelRevision.IsBound() ? queries_.levelRevision.Execute() : 0};
    auto painter = painters_.Step(world_, volume.component, query);
    if (!painter) {
        return Result<void>::Failure(painter.Error());
    }

    isSearching_ = isSearching_ || painter.Value() == VolumePainterState::Unknown;
    return painter.Value() == VolumePainterState::None
               ? AddIssue(out, Problem::NothingDrawsToVolume)
               : Result<void>::Success();
}

Result<void> VirtualTextureStatus::CheckTerrainFit(const VirtualTextureVolumeFacts& volume,
                                                   Array<Issue>& out) const noexcept {
    struct Fit {
        EntityRef align{VirtualTextureEditorAllocator()};
        bool snaps = false;
        bool scales = false;
    };

    Fit fit;
    auto read = world_.With<VirtualTextureVolumeComponent>(
        volume.component, [&](VirtualTextureVolumeComponent& component) noexcept -> Result<void> {
            fit.snaps = component.SnapsBoundsToTerrain() && !component.BoundsAlignActor().IsNull();
            fit.scales = component.IsScalabilityEnabled();
            auto align = component.BoundsAlignActor().ToRef(VirtualTextureEditorAllocator());
            if (!align) {
                return Result<void>::Failure(align.Error());
            }

            fit.align = Move(align.Value());
            return Result<void>::Success();
        });
    if (!read || !fit.snaps) {
        return read;
    }

    auto level = world_.GetActorLevel(world_.GetOwningActor(volume.component));
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    const ObjectHandle actor = world_.GetOwningActor(world_.Resolve(fit.align, level.Value()));
    if (actor.IsNull()) {
        return Result<void>::Success();
    }

    auto terrain = FindVolumeTerrain(world_, actor);
    if (!terrain) {
        return Result<void>::Failure(terrain.Error());
    }

    if (!terrain.Value()) {
        return Result<void>::Success();
    }

    if (!CoversTerrain(render::RuntimeVirtualTextureSpace(volume.world), *terrain.Value())) {
        if (auto added = AddIssue(out, Problem::VolumeMissesTerrain); !added) {
            return added;
        }
    }

    return fit.scales ? AddIssue(out, Problem::VolumeScalability) : Result<void>::Success();
}

Result<void> VirtualTextureStatus::ReadPrimitive(ObjectHandle primitive,
                                                 Drawer& out) const noexcept {
    auto isTerrainPart = IsWorldObjectOf(world_, primitive, ObjectTypeIdOf<TerrainComponent>());
    if (!isTerrainPart) {
        return Result<void>::Failure(isTerrainPart.Error());
    }

    // 지형 component의 목록은 proxy가 가진다. 범위는 그 component의 것만 본다.
    if (isTerrainPart.Value()) {
        auto read = world_.With<TerrainProxy>(
            world_.GetOwningActor(primitive), [&](TerrainProxy& proxy) noexcept {
                out.mainPass = proxy.virtualTextureMainPass;
                return out.SetTextures(proxy.virtualTextures.View());
            });
        out.canDraw = true;
        out.usesMainPass = true;
        return read ? AddTerrainPart(primitive, out) : Move(read);
    }

    auto canDraw = CanDrawToVirtualTexture(world_, primitive);
    auto isMesh = IsWorldObjectOf(world_, primitive, ObjectTypeIdOf<MeshComponent>());
    if (!canDraw || !isMesh) {
        return Result<void>::Failure(!canDraw ? canDraw.Error() : isMesh.Error());
    }

    out.canDraw = canDraw.Value();
    out.usesMainPass = isMesh.Value();
    auto read = world_.With<PrimitiveComponent>(
        primitive, [&](PrimitiveComponent& component) noexcept -> Result<void> {
            out.mainPass = component.VirtualTextureMainPass();
            auto listed = out.SetTextures(component.VirtualTextures());
            return listed ? out.bounds.TryPushBack(component.Bounds()) : Move(listed);
        });
    if (!read || !out.canDraw) {
        return read;
    }

    return world_.With<MeshComponent>(primitive, [&](MeshComponent& mesh) noexcept {
        auto added = Result<void>::Success();
        for (usize slot = 0; added && slot < mesh.NumMaterials(); ++slot) {
            added = out.AddMaterial(mesh.RenderMaterial(static_cast<uint32>(slot)));
        }

        return added;
    });
}

Result<void> VirtualTextureStatus::ReadTerrain(ObjectHandle proxy, Drawer& out) const noexcept {
    Array<ObjectHandle> components(VirtualTextureEditorAllocator());
    out.canDraw = true;
    out.usesMainPass = true;
    auto read = world_.With<TerrainProxy>(proxy, [&](TerrainProxy& terrain) noexcept {
        out.mainPass = terrain.virtualTextureMainPass;
        auto listed = out.SetTextures(terrain.virtualTextures.View());
        return listed ? components.TryAppend(terrain.Components()) : Move(listed);
    });
    for (usize index = 0; read && index < components.Size(); ++index) {
        if (components[index].IsNull()) {
            continue;
        }

        auto isPart =
            IsWorldObjectOf(world_, components[index], ObjectTypeIdOf<TerrainComponent>());
        if (!isPart) {
            return Result<void>::Failure(isPart.Error());
        }

        if (isPart.Value()) {
            read = AddTerrainPart(components[index], out);
        }
    }

    return read;
}

Result<void> VirtualTextureStatus::AddTerrainPart(ObjectHandle component,
                                                  Drawer& out) const noexcept {
    return world_.With<TerrainComponent>(
        component, [&](TerrainComponent& part) noexcept -> Result<void> {
            if (!part.IsRegistered()) {
                return Result<void>::Success();
            }

            auto added = out.bounds.TryPushBack(part.Bounds());
            for (usize index = 0; added && index < part.RenderMaterialCount(); ++index) {
                added = out.AddMaterial(SceneMaterialRef(part.RenderMaterial(index)));
            }

            return added;
        });
}

Optional<Problem> VirtualTextureStatus::FindEntryProblem(
    const Drawer& drawer, AssetId texture, const VirtualTextureVolumeFacts* used,
    Span<const material::MaterialShaderTraitsFixed> traits, bool knowsMaterials) const noexcept {
    if (IsUnsaved(texture)) {
        return Problem::EntryUnsaved;
    }

    // 어느 볼륨을 쓸지 확실하지 않으면 모두에 그려지지 않을 때만 문제다.
    Optional<Problem> problem;
    for (const VirtualTextureVolumeFacts& volume : volumes_.All()) {
        if (volume.texture != texture || !VirtualTextureVolumeList::MayBeUsed(volume, used)) {
            continue;
        }

        const render::RuntimeVirtualTextureSpace space(volume.world);
        const Box<double> range(Vec3d::Zero(), space.size);
        // 아직 읽지 않은 메시는 크기가 0이라 어디에 있는지 모른다.
        bool mayTouch = drawer.bounds.IsEmpty();
        for (const ComponentBounds& bounds : drawer.bounds) {
            mayTouch = mayTouch || bounds.boxExtent == Vec3d::Zero() ||
                       render::RuntimeVirtualTextureSpace::Overlaps(range, space.ToLocal(bounds));
        }

        bool mayOutput = !knowsMaterials || !volume.content;
        for (const material::MaterialShaderTraitsFixed& found : traits) {
            mayOutput = mayOutput ||
                        render::RuntimeVirtualTexturePixelNeeded(
                            found, static_cast<uint32>(
                                       render::RuntimeVirtualTexturePassOutputOf(*volume.content)));
        }

        if (mayTouch && mayOutput) {
            return {};
        }

        if (!problem) {
            problem = mayTouch ? Problem::EntryHasNoOutput : Problem::EntryOutsideVolume;
        }
    }

    if (problem) {
        return problem;
    }

    return volumes_.Contains(texture) ? Problem::EntryVolumeNotUsed : Problem::EntryHasNoVolume;
}

Result<void> VirtualTextureStatus::CheckDrawer(const Drawer& drawer,
                                               Array<Issue>& out) const noexcept {
    // 머티리얼마다 한 번만 찾는다.
    Array<material::MaterialShaderTraitsFixed> traits(VirtualTextureEditorAllocator());
    bool knowsMaterials = !drawer.materials.IsEmpty();

    bool hasTexture = false;
    // 그 칸의 페이지에 그려지거나, 그려지는지 아직 모르는 칸이 있다.
    bool mayBeDrawn = false;
    bool isHidden = false;
    for (usize index = 0; index < drawer.textures.Size(); ++index) {
        const AssetId texture = drawer.textures[index];
        // 렌더러는 빈 칸과 되풀이된 칸을 건너뛴다.
        bool isRepeated = false;
        for (const AssetId& other : drawer.textures.View().Left(index)) {
            isRepeated = isRepeated || other == texture;
        }

        if (texture.IsNull() || isRepeated) {
            continue;
        }

        if (!hasTexture && drawer.canDraw) {
            for (const SceneMaterialRef& material : drawer.materials) {
                material::MaterialShaderTraitsFixed found;
                found.engineDefaultMaterial = material.IsNull();
                const bool isKnown =
                    material.IsNull() ||
                    (queries_.findTraits.IsBound() && queries_.findTraits.Execute(material, found));
                knowsMaterials = knowsMaterials && isKnown;
                if (isKnown) {
                    if (auto pushed = traits.TryPushBack(found); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        hasTexture = true;
        if (!drawer.canDraw) {
            continue;
        }

        const VirtualTextureVolumeFacts* const used = volumes_.FindUsed(texture);
        isHidden = isHidden || (used != nullptr && used->hidesPrimitives &&
                                HidesInEveryChoice(volumes_, *used));
        const Optional<Problem> problem =
            FindEntryProblem(drawer, texture, used, traits.View(), knowsMaterials);
        mayBeDrawn = mayBeDrawn || !problem;
        if (problem) {
            if (auto added = AddIssue(out, *problem, static_cast<uint32>(index)); !added) {
                return added;
            }
        }
    }

    if (!hasTexture) {
        return Result<void>::Success();
    }

    if (!drawer.canDraw) {
        if (auto added = AddIssue(out, Problem::UndrawableKind); !added) {
            return added;
        }
    }

    // 그릴 수 없는 종류는 볼륨이 숨기지 않는다(8.2절).
    const bool isLeftOut =
        drawer.usesMainPass &&
        (drawer.mainPass == VirtualTextureMainPass::Never ||
         (drawer.mainPass == VirtualTextureMainPass::FromVirtualTexture && isHidden &&
          queries_.drawsVirtualTextures.IsBound() && queries_.drawsVirtualTextures.Execute()));
    return isLeftOut && !mayBeDrawn ? AddIssue(out, Problem::NotVisible) : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
