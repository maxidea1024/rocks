#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

#include "../PoseUpdateRateSettings.h"
#include "../RenderLodSettings.h"

// 화면 크기로 메시 LOD를 고른다(Docs/Design/EngineRuntime 30.9절 ML2·ML3). 정적 메시는 고른 LOD를
// 컴포넌트에 적고 LOD를 다시 보게 한다. 스킨 메시는 새 LOD를 먼저 올리고, 준비되면 컴포넌트에
// 알린다. 그러면 다음 Tick이 자세와 LOD를 함께 바꾼다.
namespace rocks {

namespace {

constexpr LogCategory LogMeshLod{"WorldIntegration.MeshLod"};

// leader가 leaderLod를 쓸 때 follower가 바꿀 LOD다. 바꾸지 않거나 leader를 따르지 않거나 그리지
// 않는 메시면 NoMeshLod다.
int32 NextFollowerLod(World& world, ObjectHandle follower, int32 leaderLod) noexcept {
    int32 next = NoMeshLod;
    (void)world.With<SkinnedMeshComponent>(
        follower, [leaderLod, &next](SkinnedMeshComponent& component) noexcept {
            if (component.FollowsLeaderLod() && component.HasRenderPrimitive()) {
                const int32 followed = component.LodForLeader(leaderLod);
                next = followed == component.RenderLod() ? NoMeshLod : followed;
            }
        });
    return next;
}

} // namespace

void RenderSceneSubsystem::KeepLodView(render::ViewId view) noexcept {
    for (usize index = 0; index < lodViewIds_.Size(); ++index) {
        if (lodViewIds_[index] == view) {
            lodViewsKept_[index] = true;
            return;
        }
    }
}

Result<void> RenderSceneSubsystem::SetLodViews(Span<const render::ViewDesc> views) noexcept {
    const usize most = lodViews_.Size() + views.Size();
    if (auto reserved = lodViews_.TryReserve(most); !reserved) {
        return reserved;
    }

    if (auto reserved = lodViewIds_.TryReserve(most); !reserved) {
        return reserved;
    }

    if (auto reserved = lodViewsKept_.TryReserve(most); !reserved) {
        return reserved;
    }

    const auto isDrawn = [views](render::ViewId id) noexcept {
        for (const render::ViewDesc& view : views) {
            if (view.id == id) {
                return true;
            }
        }

        return false;
    };
    usize kept = 0;
    for (usize index = 0; index < lodViews_.Size(); ++index) {
        if (lodViewsKept_[index] && !isDrawn(lodViewIds_[index])) {
            lodViews_[kept] = lodViews_[index];
            lodViewIds_[kept] = lodViewIds_[index];
            lodViewsKept_[kept] = false;
            ++kept;
        }
    }

    // 줄이기와, 용량을 앞에서 잡은 늘리기는 실패하지 않는다.
    (void)lodViews_.TryResize(kept);
    (void)lodViewIds_.TryResize(kept);
    (void)lodViewsKept_.TryResize(kept);
    for (const render::ViewDesc& view : views) {
        (void)lodViews_.TryPushBack(MeshLodViewOf(view));
        (void)lodViewIds_.TryPushBack(view.id);
        (void)lodViewsKept_.TryPushBack(false);
    }

    return Result<void>::Success();
}

void RenderSceneSubsystem::MeasureMeshes() noexcept {
    // 그린 view가 없으면 아무 메시도 보이지 않았다.
    if (lodViews_.IsEmpty()) {
        return;
    }

    const double margin = pose_update_rate_settings::VisibilityMargin();
    for (const ObjectHandle mesh : measuredMeshes_) {
        (void)world_->With<SkinnedMeshComponent>(
            mesh, [this, margin](SkinnedMeshComponent& component) noexcept {
                const ComponentBounds& bounds = component.Bounds();
                component.SetRenderedScreenSize(static_cast<float>(ShownMeshScreenSize(
                    lodViews_.View(), bounds.origin, bounds.sphereRadius, margin)));
            });
    }
}

void RenderSceneSubsystem::ClearLodViews() noexcept {
    lodViews_.Clear();
    lodViewIds_.Clear();
    lodViewsKept_.Clear();
}

void RenderSceneSubsystem::PrepareMeshLods() noexcept {
    const int32 forcedLod = render_lod_settings::ForcedLod();
    const bool forcedChanged = forcedLod != forcedLod_;
    forcedLod_ = forcedLod;
    ++lodSerial_;
    lodFailed_ = false;
    measuredMeshes_.Clear();
    const uint32 count = static_cast<uint32>(primitives_.Size());
    for (uint32 index = 0; index < count; ++index) {
        Primitive& primitive = primitives_[index];
        const bool waiting = primitive.state == PrimitiveState::Pending;
        const bool owned =
            waiting || (primitive.state == PrimitiveState::Live && !primitive.superseded);
        const bool isSkinned = primitive.kind == render::RenderInstanceKind::SkinnedMesh;
        if (owned && isSkinned) {
            PrepareSkinnedLod(primitive);
        }

        if (!owned || isSkinned) {
            meshLods_.Remove(index);
            continue;
        }

        primitive.lodDirty = primitive.lodDirty || forcedChanged;
        // 인스턴스 묶음은 묶음의 경계로 고르지 않는다: 가까운 인스턴스까지 거친 LOD가 된다
        // (43.12절). 컴포넌트가 정한 LOD 하나를 쓴다.
        if (primitive.kind == render::RenderInstanceKind::InstancedStaticMesh) {
            meshLods_.Remove(index);
            continue;
        }

        // 스플라인 메시는 곡선이 바뀌면 경계도 바뀐다.
        if (waiting || primitive.lodDirty || primitive.transformDirty || primitive.splineDirty ||
            primitive.lodEntryMissing) {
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

    lodFailureReported_ = lodFailureReported_ && lodFailed_;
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
    primitives_[index].lodEntryMissing = false;
    if (!selects || !selects.Value()) {
        meshLods_.Remove(index);
        return;
    }

    if (auto stored = meshLods_.Set(index, entry); !stored) {
        primitives_[index].lodEntryMissing = true;
        ReportLodFailure(primitives_[index].component, stored.Error());
    }
}

void RenderSceneSubsystem::PrepareSkinnedLod(const Primitive& primitive) noexcept {
    // 아직 그린 것이 없으면 멈출 자세도 없으므로 바로 정한다.
    const bool drawn = primitive.IsDrawn() || primitive.predecessor != NoPrimitive;
    int32 current = 0;
    // 화면 크기로 고른 값과, 컴포넌트가 그 값으로 고를 LOD다.
    int32 desired = NoMeshLod;
    int32 wanted = 0;
    // 앞서 알린 값으로 컴포넌트가 고를 LOD다. 아직 Tick하지 않았으면 지금 LOD와 다르다.
    int32 told = 0;
    bool posed = false;
    // 알린 LOD를 계속 쥔다 / wanted를 올린다. 둘 다 거짓이면 올릴 것이 없다.
    bool holds = false;
    bool loads = false;
    bool ready = true;
    const Result<bool> read = world_->With<SkinnedMeshComponent>(
        primitive.component, [&](SkinnedMeshComponent& component) noexcept {
            const SkinnedMeshShared* mesh = component.LoadedSkinnedMesh();
            if (mesh == nullptr || mesh->lods.IsEmpty()) {
                return false;
            }

            current = component.RenderLod();
            wanted = current;
            told = current;
            posed = component.HasSkinningFrame();
            if (component.WantsRenderedScreenSize() &&
                !measuredMeshes_.TryPushBack(primitive.component)) {
                // 재지 못한 메시는 가까이 있는 것으로 본다.
                component.SetRenderedScreenSize(NumericLimits<float>::Max());
            }

            // leader의 LOD를 따르는 메시는 leader가 바꾼다.
            if (component.FollowsLeaderLod()) {
                return true;
            }

            const ComponentBounds& bounds = component.Bounds();
            told = component.LodForDesired(component.DesiredLodFromRender());
            desired = SelectSkinnedMeshLod(lodViews_.View(), bounds.origin, bounds.sphereRadius,
                                           mesh->lodThresholds.View(), current,
                                           render_lod_settings::SkeletalMeshRadiusScale());
            if (desired != NoMeshLod) {
                wanted = component.LodForDesired(desired);
            }

            // 알린 LOD를 놓으면 Tick이 올라와 있지 않은 LOD로 바꾼다. 지금 LOD로 돌아왔을 때만
            // 알린 것을 거둔다.
            const bool withdraws = desired != NoMeshLod && wanted == current;
            holds = drawn && told != current && !withdraws;
            loads = drawn && told == current && wanted != current;
            if (!holds && !loads) {
                return true;
            }

            for (const ObjectHandle follower : component.FollowerPoseComponents()) {
                const int32 next = NextFollowerLod(*world_, follower, holds ? told : wanted);
                if (next == NoMeshLod) {
                    continue;
                }

                if (holds) {
                    KeepToldPreload(follower, next);
                } else {
                    ready = PreloadSkinnedLod(follower, next) && ready;
                }
            }

            return true;
        });
    if (!read || !read.Value()) {
        return;
    }

    // 컴포넌트가 LOD를 바꾼 뒤 그 LOD를 그릴 때까지는 올린 것을 놓지 않는다.
    KeepPreload(primitive, current);
    if (holds) {
        KeepToldPreload(primitive.component, told);
        // 컴포넌트가 알린 LOD를 쓴 뒤에 다른 LOD를 본다.
        desired = wanted == told ? desired : NoMeshLod;
    } else if (loads && !(PreloadSkinnedLod(primitive.component, wanted) && ready)) {
        return;
    }

    // 자세를 구한 적이 없으면 Tick을 기다리지 않는다(Tick하지 않는 편집 World).
    const bool applies = !posed && (told != current || wanted != current);
    if (desired == NoMeshLod && !applies) {
        return;
    }

    (void)world_->With<SkinnedMeshComponent>(
        primitive.component, [desired, applies](SkinnedMeshComponent& component) noexcept {
            if (desired != NoMeshLod) {
                component.SetDesiredLodFromRender(desired);
            }

            if (applies) {
                (void)component.UpdateLodStatus();
            }
        });
}

RenderMeshKey RenderSceneSubsystem::SkinnedMeshKeyOf(ObjectHandle component,
                                                     int32 lod) const noexcept {
    const AssetLease* held = MeshLeaseOf(component);
    return RenderMeshKey{MeshAssetOf(component), static_cast<uint32>(lod), RenderMeshKind::Skinned,
                         held != nullptr ? held->Object() : ObjectHandle{}};
}

void RenderSceneSubsystem::KeepPreload(const Primitive& primitive, int32 lod) noexcept {
    SkinnedLodPreload* preload = lodPreloads_.Find(primitive.component);
    // LOD 번호가 같아도 메시나 판이 바뀌었으면 쓸 일이 없다.
    if (preload == nullptr || preload->mesh != SkinnedMeshKeyOf(primitive.component, lod)) {
        return;
    }

    const bool switched =
        primitive.state == PrimitiveState::Live && primitive.mesh == preload->mesh;
    if (!switched) {
        preload->serial = lodSerial_;
    }
}

void RenderSceneSubsystem::KeepToldPreload(ObjectHandle component, int32 lod) noexcept {
    const SkinnedLodPreload* preload = lodPreloads_.Find(component);
    // 고정 LOD나 부착 부모를 따라 바뀌는 LOD는 올려 둔 것이 없다.
    if (preload != nullptr && preload->mesh == SkinnedMeshKeyOf(component, lod)) {
        (void)PreloadSkinnedLod(component, lod);
    }
}

bool RenderSceneSubsystem::PreloadSkinnedLod(ObjectHandle component, int32 lod) noexcept {
    const RenderMeshKey mesh = SkinnedMeshKeyOf(component, lod);
    auto found = lodPreloads_.FindOrAddWith(component, [this]() noexcept {
        return Result<SkinnedLodPreload>::Success(SkinnedLodPreload(allocator_));
    });
    if (!found) {
        ReportLodFailure(component, found.Error());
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

    if (!preload.meshUsed) {
        if (auto used = connection_->UseMesh(mesh, MeshLeaseOf(component)); !used) {
            ReportLodFailure(component, used.Error());
            return false;
        }

        preload.meshUsed = true;
    }

    MeshRenderInfo info;
    if (!connection_->FindMesh(mesh, info)) {
        return false;
    }

    if (info.state == MeshRenderState::Failed || info.state == MeshRenderState::Empty) {
        preload.failed = true;
        const ErrorCode error =
            info.state == MeshRenderState::Failed ? info.error : ErrorCode::NotFound;
        Log::Warning(LogMeshLod,
                     "LOD {Lod} of skinned mesh {Asset} could not be prepared ({Error}); component "
                     "#{Slot} keeps its current LOD",
                     lod, mesh.asset, ErrorCodeName(error), component.slot);
        return false;
    }

    if (info.desc == nullptr || info.state != MeshRenderState::Ready ||
        !UsePreloadMaterials(component, info, preload)) {
        return false;
    }

    for (const SceneMaterialRef& material : preload.materials) {
        if (material.IsNull()) {
            continue;
        }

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
    const Span<const uint32> slots = info.sectionMaterialIndices;
    for (usize section = slots.Size(); section < preload.materials.Size(); ++section) {
        ReleasePreloadMaterial(preload.materials[section]);
    }

    if (auto resized = preload.materials.TryResize(slots.Size()); !resized) {
        ReportLodFailure(component, resized.Error());
        return false;
    }

    ErrorCode error = ErrorCode::None;
    (void)world_->With<SkinnedMeshComponent>(component, [&](SkinnedMeshComponent& mesh) noexcept {
        for (usize section = 0; section < slots.Size(); ++section) {
            SceneMaterialRef& held = preload.materials[section];
            const SceneMaterialRef material = mesh.RenderMaterial(slots[section]);
            if (held == material) {
                continue;
            }

            ReleasePreloadMaterial(held);
            if (auto used = connection_->UseMaterial(material); !used) {
                error = used.Error();
                continue;
            }

            held = material;
        }
    });
    if (error != ErrorCode::None) {
        ReportLodFailure(component, error);
        return false;
    }

    return true;
}

void RenderSceneSubsystem::ReleasePreloadMaterial(SceneMaterialRef& material) noexcept {
    if (!material.IsNull() && !releasedMaterials_.TryPushBack(material)) {
        connection_->UnuseMaterial(material);
    }

    material = SceneMaterialRef{};
}

void RenderSceneSubsystem::ReleasePreload(SkinnedLodPreload& preload) noexcept {
    for (SceneMaterialRef& material : preload.materials) {
        ReleasePreloadMaterial(material);
    }

    preload.materials.Clear();
    if (preload.meshUsed && !releasedMeshes_.TryPushBack(preload.mesh)) {
        connection_->UnuseMesh(preload.mesh);
    }

    preload.meshUsed = false;
}

void RenderSceneSubsystem::ReportLodFailure(ObjectHandle component, ErrorCode error) noexcept {
    lodFailed_ = true;
    if (lodFailureReported_) {
        return;
    }

    lodFailureReported_ = true;
    Log::Error(LogMeshLod,
               "The LOD of the mesh of component #{Slot} could not follow its screen size "
               "({Error}); it keeps its current LOD until a later frame succeeds",
               component.slot, ErrorCodeName(error));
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
