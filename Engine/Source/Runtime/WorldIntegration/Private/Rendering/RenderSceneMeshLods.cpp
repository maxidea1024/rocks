#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

#include "../RenderLodSettings.h"

// 화면 크기로 메시 LOD를 고른다(Docs/Design/EngineRuntime 30.9절 ML2·ML3). 정적 메시는 고른 LOD를
// 컴포넌트에 적고 LOD를 다시 보게 한다. 스킨 메시는 새 LOD를 먼저 올리고, 준비되면 컴포넌트에
// 알린다. 그러면 다음 Tick이 자세와 LOD를 함께 바꾼다.
namespace rocks {

namespace {

constexpr LogCategory LogMeshLod{"WorldIntegration.MeshLod"};

} // namespace

Result<void> RenderSceneSubsystem::KeepLodView(render::ViewId view) noexcept {
    for (usize index = 0; index < lodViewIds_.Size(); ++index) {
        if (lodViewIds_[index] != view) {
            continue;
        }

        if (auto kept = keptLodViews_.TryPushBack(lodViews_[index]); !kept) {
            return kept;
        }

        if (auto kept = keptLodViewIds_.TryPushBack(view); !kept) {
            (void)keptLodViews_.TryPopBack();
            return kept;
        }

        break;
    }

    return Result<void>::Success();
}

Result<void> RenderSceneSubsystem::SetLodViews(Span<const render::ViewDesc> views) noexcept {
    lodViews_.Clear();
    lodViewIds_.Clear();
    const usize count = views.Size() + keptLodViews_.Size();
    Result<void> reserved = lodViews_.TryReserve(count);
    if (reserved) {
        reserved = lodViewIds_.TryReserve(count);
    }

    if (reserved) {
        // 용량을 앞에서 잡았다.
        for (const render::ViewDesc& view : views) {
            (void)lodViews_.TryPushBack(MeshLodViewOf(view));
            (void)lodViewIds_.TryPushBack(view.id);
        }

        (void)lodViews_.TryAppend(keptLodViews_.View());
        (void)lodViewIds_.TryAppend(keptLodViewIds_.View());
    }

    keptLodViews_.Clear();
    keptLodViewIds_.Clear();
    return reserved;
}

void RenderSceneSubsystem::PrepareMeshLods() noexcept {
    const int32 forcedLod = render_lod_settings::ForcedLod();
    const bool forcedChanged = forcedLod != forcedLod_;
    forcedLod_ = forcedLod;
    ++lodSerial_;
    const uint32 count = static_cast<uint32>(primitives_.Size());
    for (uint32 index = 0; index < count; ++index) {
        Primitive& primitive = primitives_[index];
        const bool waiting = primitive.state == PrimitiveState::Pending;
        const bool owned =
            waiting || (primitive.state == PrimitiveState::Live && !primitive.superseded);
        if (owned && primitive.kind == RenderMeshKind::Skinned) {
            PrepareSkinnedLod(primitive);
        }

        if (!owned || primitive.kind != RenderMeshKind::Static) {
            meshLods_.Remove(index);
            continue;
        }

        primitive.lodDirty = primitive.lodDirty || forcedChanged;
        if (waiting || primitive.lodDirty || primitive.transformDirty) {
            RefreshStaticLod(index);
        }
    }

    meshLods_.Select(lodViews_.View(), render_lod_settings::StaticMeshDistanceScale(),
                     [this](uint32 index, int32 lod) noexcept {
                         (void)world_->With<StaticMeshComponent>(
                             primitives_[index].component,
                             [lod](StaticMeshComponent& component) noexcept {
                                 component.SetDesiredLodFromRender(lod);
                             });
                         primitives_[index].lodDirty = true;
                     });

    // 이번에 쓰지 않은 것은 바뀐 뒤 남은 것이거나 원하는 LOD가 달라진 것이다.
    if (!lodPreloads_.IsEmpty()) {
        lodPreloads_.ForEach([this](const ObjectHandle&, SkinnedLodPreload& preload) noexcept {
            if (preload.serial != lodSerial_) {
                ReleasePreload(preload);
            }
        });
        (void)lodPreloads_.EraseIf(
            [this](const ObjectHandle&, const SkinnedLodPreload& preload) noexcept {
                return preload.serial != lodSerial_;
            });
    }
}

void RenderSceneSubsystem::RefreshStaticLod(uint32 index) noexcept {
    MeshLodTableEntry entry;
    const Result<bool> selects = world_->With<StaticMeshComponent>(
        primitives_[index].component, [&entry](StaticMeshComponent& component) noexcept {
            if (component.RuntimeMesh() || !component.SelectsLodByScreenSize()) {
                return false;
            }

            const Span<const float> sizes = component.LoadedMeshInfo().lodScreenSizes.View();
            entry.lodCount = static_cast<uint32>(math::Min(sizes.Size(), usize(StaticMeshMaxLods)));
            for (uint32 lod = 0; lod < entry.lodCount; ++lod) {
                entry.screenSizes[lod] = sizes[lod];
            }

            const ComponentBounds& bounds = component.Bounds();
            entry.center = bounds.origin;
            entry.radius = bounds.sphereRadius;
            entry.minLod = component.ComputeMinLod();
            entry.lod = component.RenderLod();
            return true;
        });
    if (!selects || !selects.Value()) {
        meshLods_.Remove(index);
        return;
    }

    if (auto stored = meshLods_.Set(index, entry); !stored && !lodAllocationReported_) {
        lodAllocationReported_ = true;
        Log::Error(LogMeshLod,
                   "The LOD of the static mesh of component #{Slot} is not selected by screen size "
                   "({Error}); it keeps LOD {Lod}",
                   primitives_[index].component.slot, ErrorCodeName(stored.Error()), entry.lod);
    }
}

void RenderSceneSubsystem::PrepareSkinnedLod(const Primitive& primitive) noexcept {
    int32 desired = NoMeshLod;
    int32 current = 0;
    int32 target = 0;
    lodFollowers_.Clear();
    const Result<bool> read = world_->With<SkinnedMeshComponent>(
        primitive.component, [&](SkinnedMeshComponent& component) noexcept {
            const SkinnedMeshShared* mesh = component.LoadedSkinnedMesh();
            if (mesh == nullptr || mesh->lods.IsEmpty()) {
                return false;
            }

            current = component.RenderLod();
            target = current;
            // leader의 LOD를 따르는 메시는 leader가 바꾼다.
            if (component.FollowsLeaderLod()) {
                return true;
            }

            const ComponentBounds& bounds = component.Bounds();
            desired = SelectSkinnedMeshLod(lodViews_.View(), bounds.origin, bounds.sphereRadius,
                                           mesh->lodThresholds.View(), current,
                                           render_lod_settings::SkeletalMeshRadiusScale());
            if (desired == NoMeshLod) {
                return true;
            }

            target = component.LodForDesired(desired);
            // 고정 LOD나 부착 부모처럼 화면 크기와 상관없이 바뀌는 LOD는 미리 올리지 않는다.
            if (target == component.LodForDesired(component.DesiredLodFromRender())) {
                target = current;
            }

            if (target != current && !lodFollowers_.TryAppend(component.FollowerPoseComponents())) {
                // 따라가는 메시를 모으지 못하면 이번에는 바꾸지 않고 다음 프레임에 다시 본다.
                desired = NoMeshLod;
                target = current;
            }

            return true;
        });
    if (!read || !read.Value()) {
        return;
    }

    // 컴포넌트가 LOD를 바꾼 뒤 그 LOD를 그릴 때까지는 올린 것을 놓지 않는다.
    KeepPreload(primitive, current);
    if (desired == NoMeshLod) {
        return;
    }

    // 아직 그린 것이 없으면 멈출 자세도 없으므로 바로 정한다.
    const bool drawn = primitive.IsDrawn() || primitive.predecessor != NoPrimitive;
    if (target != current && drawn) {
        bool ready = PreloadSkinnedLod(primitive.component, target);
        for (const ObjectHandle follower : lodFollowers_) {
            int32 next = NoMeshLod;
            (void)world_->With<SkinnedMeshComponent>(
                follower, [target, &next](SkinnedMeshComponent& component) noexcept {
                    if (component.FollowsLeaderLod() && component.HasRenderPrimitive()) {
                        const int32 followed = component.LodForLeader(target);
                        next = followed == component.RenderLod() ? NoMeshLod : followed;
                    }
                });
            ready = (next == NoMeshLod || PreloadSkinnedLod(follower, next)) && ready;
        }

        if (!ready) {
            return;
        }
    }

    (void)world_->With<SkinnedMeshComponent>(primitive.component,
                                             [desired](SkinnedMeshComponent& component) noexcept {
                                                 component.SetDesiredLodFromRender(desired);
                                             });
}

void RenderSceneSubsystem::KeepPreload(const Primitive& primitive, int32 lod) noexcept {
    SkinnedLodPreload* preload = lodPreloads_.Find(primitive.component);
    if (preload == nullptr || preload->mesh.lod != static_cast<uint32>(lod)) {
        return;
    }

    const bool switched =
        primitive.state == PrimitiveState::Live && primitive.mesh == preload->mesh;
    if (!switched) {
        preload->serial = lodSerial_;
    }
}

bool RenderSceneSubsystem::PreloadSkinnedLod(ObjectHandle component, int32 lod) noexcept {
    const AssetLease* held = MeshLeaseOf(component);
    const RenderMeshKey mesh{MeshAssetOf(component), static_cast<uint32>(lod),
                             RenderMeshKind::Skinned,
                             held != nullptr ? held->Object() : ObjectHandle{}};
    auto found = lodPreloads_.FindOrAddWith(component, [this]() noexcept {
        return Result<SkinnedLodPreload>::Success(SkinnedLodPreload(allocator_));
    });
    if (!found) {
        // 할당에 실패하면 다음 프레임에 다시 한다.
        return false;
    }

    SkinnedLodPreload& preload = *found.Value().value;
    if (preload.mesh != mesh) {
        ReleasePreload(preload);
        preload.mesh = mesh;
        preload.failed = false;
    }

    preload.serial = lodSerial_;
    if (preload.failed) {
        return false;
    }

    const auto fail = [&](ErrorCode error) noexcept {
        preload.failed = true;
        Log::Warning(LogMeshLod,
                     "LOD {Lod} of skinned mesh {Asset} could not be prepared ({Error}); component "
                     "#{Slot} keeps its current LOD",
                     lod, mesh.asset, ErrorCodeName(error), component.slot);
        return false;
    };
    if (!preload.meshUsed) {
        if (auto used = connection_->UseMesh(mesh, held); !used) {
            return fail(used.Error());
        }

        preload.meshUsed = true;
    }

    MeshRenderInfo info;
    if (!connection_->FindMesh(mesh, info)) {
        return false;
    }

    if (info.state == MeshRenderState::Failed) {
        return fail(info.error);
    }

    if (info.desc == nullptr || info.state != MeshRenderState::Ready) {
        return false;
    }

    if (!preload.materialsUsed && !UsePreloadMaterials(component, info, preload)) {
        return false;
    }

    for (const SceneMaterialRef& material : preload.materials) {
        MaterialRenderInfo materialInfo;
        if (!connection_->FindMaterial(material, materialInfo)) {
            return false;
        }

        // 쓸 수 없는 머티리얼은 기다리지 않는다(section을 엔진 기본 머티리얼로 그린다).
        if (materialInfo.state != MaterialRenderState::Failed &&
            (materialInfo.state != MaterialRenderState::Ready ||
             connection_->ShaderReadinessOf(material) == RenderSceneShaderReadiness::Waiting)) {
            return false;
        }
    }

    return true;
}

bool RenderSceneSubsystem::UsePreloadMaterials(ObjectHandle component, const MeshRenderInfo& info,
                                               SkinnedLodPreload& preload) noexcept {
    if (!preload.materials.TryReserve(info.sectionMaterialIndices.Size())) {
        return false;
    }

    (void)world_->With<SkinnedMeshComponent>(component, [&](SkinnedMeshComponent& mesh) noexcept {
        for (const uint32 slot : info.sectionMaterialIndices) {
            const SceneMaterialRef material = mesh.RenderMaterial(slot);
            // 요청하지 못한 머티리얼은 LOD를 바꿀 때 PrepareSectionMaterials가 알린다.
            if (!material.IsNull() && connection_->UseMaterial(material)) {
                (void)preload.materials.TryPushBack(material);
            }
        }
    });
    preload.materialsUsed = true;
    return true;
}

void RenderSceneSubsystem::ReleasePreload(SkinnedLodPreload& preload) noexcept {
    for (const SceneMaterialRef& material : preload.materials) {
        if (!releasedMaterials_.TryPushBack(material)) {
            connection_->UnuseMaterial(material);
        }
    }

    preload.materials.Clear();
    preload.materialsUsed = false;
    if (preload.meshUsed && !releasedMeshes_.TryPushBack(preload.mesh)) {
        connection_->UnuseMesh(preload.mesh);
    }

    preload.meshUsed = false;
}

void RenderSceneSubsystem::ClearMeshLods() noexcept {
    lodPreloads_.ForEach([this](const ObjectHandle&, SkinnedLodPreload& preload) noexcept {
        ReleasePreload(preload);
    });
    lodPreloads_.Clear();
    for (uint32 index = 0; index < static_cast<uint32>(primitives_.Size()); ++index) {
        meshLods_.Remove(index);
    }
}

} // namespace rocks
