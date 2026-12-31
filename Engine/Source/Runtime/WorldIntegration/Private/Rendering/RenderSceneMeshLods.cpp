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
#include <WorldIntegration/Textures/TextureViewpoint.h>

#include "../PoseUpdateRateSettings.h"
#include "../RenderLodSettings.h"

// 화면 크기로 메시 LOD를 고른다(Docs/Design/EngineRuntime 30.9절 ML2·ML3). 정적 메시는 고른 LOD를
// 컴포넌트에 적고 LOD를 다시 보게 한다. 스킨 메시는 새 LOD를 먼저 올리고, 준비되면 컴포넌트에
// 알린다. 그러면 다음 Tick이 자세와 LOD를 함께 바꾼다.
namespace rocks {

namespace {

constexpr LogCategory LogMeshLod{"WorldIntegration.MeshLod"};

// Polyte가 머티리얼을 그리지 못하는가다.
bool BlocksPolyte(const MaterialRenderInfo& info, bool allowsMasked) noexcept {
    // 쓸 수 없는 머티리얼은 엔진 기본 머티리얼(불투명)로 바뀐다.
    if (info.state != MaterialRenderState::Ready) {
        return false;
    }

    return info.polyte == material::PolyteMaterialSupport::Unsupported ||
           (info.polyte == material::PolyteMaterialSupport::Masked && !allowsMasked);
}

// view가 스킨 메시를 Polyte로 그리는 경로인가다. 렌더러는 경로 추적 view를 Forward+로 다룬다.
bool DrawsPolyteViews(const render::ViewDesc& view) noexcept {
    return view.renderPath == render::RenderPath::Deferred &&
           view.renderMode != render::RenderMode::PathTracing;
}

// 간접 조명이 메시의 표면을 읽는 view인가다. 렌더러는 쓸 수 없는 방식을 Radia나 voxel로 낮추므로
// 어느 방식이든 요청이 있으면 읽는 것으로 본다. 경로 추적은 간접 조명을 따로 구하지 않는다.
bool ReadsIndirectMeshes(const render::ViewDesc& view) noexcept {
    return view.renderMode != render::RenderMode::PathTracing &&
           (view.radiaVisualization != render::RadiaVisualization::None ||
            view.post.dynamicGlobalIlluminationMethod != render::DynamicGiMethod::None);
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

    if (auto reserved = textureViewpoints_.TryReserve(most); !reserved) {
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
            textureViewpoints_[kept] = textureViewpoints_[index];
            ++kept;
        }
    }

    // 줄이기와, 용량을 앞에서 잡은 늘리기는 실패하지 않는다.
    (void)lodViews_.TryResize(kept);
    (void)lodViewIds_.TryResize(kept);
    (void)lodViewsKept_.TryResize(kept);
    (void)textureViewpoints_.TryResize(kept);
    for (const render::ViewDesc& view : views) {
        MeshLodView made = MeshLodViewOf(view);
        made.drawsPolyte = DrawsPolyteViews(view);
        made.isPathTraced = view.renderMode == render::RenderMode::PathTracing;
        made.readsIndirectMeshes = ReadsIndirectMeshes(view);
        (void)lodViews_.TryPushBack(made);
        (void)lodViewIds_.TryPushBack(view.id);
        (void)lodViewsKept_.TryPushBack(false);
        (void)textureViewpoints_.TryPushBack(TextureViewpointOf(view));
    }

    // view가 없으면 LOD를 고르지 않으므로 앞 값을 둔다.
    if (!lodViews_.IsEmpty()) {
        lodViewsDrawPolyte_ = false;
        for (const MeshLodView& view : lodViews_) {
            lodViewsDrawPolyte_ = lodViewsDrawPolyte_ || view.drawsPolyte;
        }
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
    textureViewpoints_.Clear();
    lodViewsDrawPolyte_ = true;
    indirectMeshesNeeded_ = false;
    indirectIdleFrames_ = 0;
}

void RenderSceneSubsystem::PrepareMeshLods() noexcept {
    const int32 forcedLod = render_lod_settings::ForcedLod();
    const bool forcedChanged = forcedLod != forcedLod_;
    forcedLod_ = forcedLod;
    const float distanceScale = render_lod_settings::StaticMeshDistanceScale();
    const bool scaleChanged = distanceScale != lodDistanceScale_;
    lodDistanceScale_ = distanceScale;
    ++lodSerial_;
    lodFailed_ = false;
    measuredMeshes_.Clear();
    UpdateIndirectMeshNeed();
    const uint32 count = static_cast<uint32>(primitives_.Size());
    for (uint32 index = 0; index < count; ++index) {
        Primitive& primitive = primitives_[index];
        const bool waiting = primitive.state == PrimitiveState::Pending;
        const bool owned = primitive.IsOwned();
        const bool isSkinned = primitive.kind == render::RenderInstanceKind::SkinnedMesh;
        if (owned && isSkinned) {
            PrepareSkinnedLod(primitive);
        }

        // 입자 행은 메시가 없다(LOD·가상 텍스처 LOD를 고르지 않는다).
        if (!owned || isSkinned || primitive.kind == render::RenderInstanceKind::Particles) {
            meshLods_.Remove(index);
            continue;
        }

        PrepareInstanceLods(index, waiting || primitive.lodDirty);
        PrepareIndirectMesh(index, waiting || primitive.lodDirty);
        primitive.lodDirty = primitive.lodDirty || forcedChanged;
        // 인스턴스 묶음은 렌더러가 인스턴스마다 고른다(Renderer 55.6절). 장면 인스턴스의 메시는
        // 컴포넌트가 정한 LOD다.
        if (primitive.kind == render::RenderInstanceKind::InstancedStaticMesh) {
            if (forcedChanged || scaleChanged) {
                NoteGroupLodSettings(primitive);
            }

            meshLods_.Remove(index);
            continue;
        }

        // 스플라인 메시는 곡선이 바뀌면 경계도 바뀐다.
        if (waiting || primitive.lodDirty || primitive.transformDirty || primitive.splineDirty ||
            primitive.lodEntryMissing) {
            RefreshStaticLod(index);
        }
    }

    meshLods_.Select(lodViews_.View(), distanceScale, [this](uint32 index, int32 lod) noexcept {
        (void)world_->With<StaticMeshComponent>(primitives_[index].component,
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

    if (!polyteBlockers_.IsEmpty()) {
        polyteBlockers_.ForEach(
            [this](const ObjectHandle&, SkinnedPolyteBlocker& blocker) noexcept {
                if (blocker.serial != lodSerial_) {
                    ReleasePolyteBlocker(blocker);
                }
            });
        (void)polyteBlockers_.EraseIf(
            [this](const ObjectHandle&, const SkinnedPolyteBlocker& blocker) noexcept {
                return blocker.serial != lodSerial_;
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
    // 화면 크기로 고른 값과, leader가 앞서 알린 값과 이번 값으로 고를 평가 LOD다.
    int32 desired = NoMeshLod;
    int32 current = 0;
    int32 told = 0;
    int32 wanted = 0;
    bool follows = false;
    bool posed = false;
    lodMembers_.Clear();
    SkinnedLodMember self;
    self.component = primitive.component;
    const Result<bool> read = world_->With<SkinnedMeshComponent>(
        primitive.component, [&](SkinnedMeshComponent& component) noexcept {
            const SkinnedMeshShared* mesh = component.LoadedSkinnedMesh();
            if (mesh == nullptr || mesh->lods.IsEmpty()) {
                return false;
            }

            self.current = component.RenderLod();
            follows = component.FollowsLeaderLod();
            if (component.WantsRenderedScreenSize() &&
                !measuredMeshes_.TryPushBack(primitive.component)) {
                // 재지 못한 메시는 가까이 있는 것으로 본다.
                component.SetRenderedScreenSize(NumericLimits<float>::Max());
            }

            if (follows) {
                return true;
            }

            posed = component.HasSkinningFrame();
            current = component.PredictedLod();
            told = component.LodForDesired(component.DesiredLodFromRender());
            wanted = told;
            const ComponentBounds& bounds = component.Bounds();
            desired = SelectSkinnedMeshLod(lodViews_.View(), bounds.origin, bounds.sphereRadius,
                                           mesh->lodThresholds.View(), current,
                                           render_lod_settings::SkeletalMeshRadiusScale());
            if (desired != NoMeshLod) {
                wanted = component.LodForDesired(desired);
            }

            self.told = component.RenderLodFor(told, component.DrawsPolyteFromRender());
            return true;
        });
    if (!read || !read.Value()) {
        return;
    }

    // 컴포넌트가 LOD를 바꾼 뒤 그 LOD를 그릴 때까지는 올린 것을 놓지 않는다.
    KeepPreload(primitive, self.current);
    // leader의 LOD를 따르는 메시는 leader가 바꾼다.
    if (follows) {
        return;
    }

    self.polyte = DecideSkinnedPolyte(primitive.component);
    Result<void> collected = Result<void>::Success();
    (void)world_->With<SkinnedMeshComponent>(
        primitive.component, [&](SkinnedMeshComponent& component) noexcept {
            self.wanted = component.RenderLodFor(wanted, self.polyte);
            collected = lodMembers_.TryPushBack(self);
            if (collected) {
                collected = AppendLodFollowers(component.FollowerPoseComponents(), told, wanted);
            }
        });
    if (!collected) {
        KeepToldPreloads(primitive.component, self.told, told);
        ReportLodFailure(primitive.component, collected.Error());
        return;
    }

    // 알린 LOD를 아직 쓰지 않은 메시, 지금과 다른 LOD를 그릴 메시, 알린 것과 다른 LOD를 그릴
    // 메시가 있는가다.
    bool waits = false;
    bool switches = false;
    bool differs = false;
    for (const SkinnedLodMember& member : lodMembers_) {
        waits = waits || member.told != member.current;
        switches = switches || member.wanted != member.current;
        differs = differs || member.wanted != member.told;
    }

    // 아직 그린 것이 없으면 멈출 자세도 없으므로 바로 정한다.
    const bool drawn = primitive.IsDrawn() || primitive.predecessor != NoPrimitive;
    bool tells = true;
    if (drawn && waits && switches) {
        // 알린 LOD를 놓으면 Tick이 올라와 있지 않은 LOD로 바꾼다. 그래서 계속 쥐고, 컴포넌트가 그
        // LOD를 쓴 뒤에 다른 LOD를 본다. 모두 지금 LOD로 돌아왔을 때만 알린 것을 거둔다.
        for (const SkinnedLodMember& member : lodMembers_) {
            if (member.told != member.current) {
                KeepToldPreload(member.component, member.told);
            }
        }

        tells = !differs;
    } else if (drawn && switches) {
        bool ready = true;
        for (const SkinnedLodMember& member : lodMembers_) {
            if (member.wanted != member.current) {
                ready = PreloadSkinnedLod(member.component, member.wanted) && ready;
            }
        }

        // 방금 올린 머티리얼은 고를 때 몰랐다. Polyte를 막으면 다음 프레임에 다시 고른다.
        for (const SkinnedLodMember& member : lodMembers_) {
            if (ready && member.polyte && member.wanted != member.current) {
                ready = DecideSkinnedPolyte(member.component);
            }
        }

        if (!ready) {
            return;
        }
    }

    if (tells) {
        for (const SkinnedLodMember& member : lodMembers_) {
            const bool polyte = member.polyte;
            (void)world_->With<SkinnedMeshComponent>(
                member.component, [polyte](SkinnedMeshComponent& component) noexcept {
                    component.SetDrawsPolyteFromRender(polyte);
                });
        }
    } else {
        desired = NoMeshLod;
    }

    // 자세를 구한 적이 없으면 Tick을 기다리지 않는다(Tick하지 않는 편집 World).
    const bool applies = !posed && (waits || switches || told != current || wanted != current);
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

Result<void> RenderSceneSubsystem::AppendLodFollowers(Span<const ObjectHandle> followers,
                                                      int32 told, int32 wanted) noexcept {
    for (const ObjectHandle follower : followers) {
        SkinnedLodMember member;
        member.component = follower;
        const Result<bool> followed = world_->With<SkinnedMeshComponent>(
            follower, [&member, told](SkinnedMeshComponent& component) noexcept {
                if (!component.FollowsLeaderLod() || !component.HasRenderPrimitive()) {
                    return false;
                }

                member.current = component.RenderLod();
                member.told = component.RenderLodFor(component.LodForLeader(told),
                                                     component.DrawsPolyteFromRender());
                return true;
            });
        if (!followed || !followed.Value()) {
            continue;
        }

        member.polyte = DecideSkinnedPolyte(follower);
        (void)world_->With<SkinnedMeshComponent>(
            follower, [&member, wanted](SkinnedMeshComponent& component) noexcept {
                member.wanted =
                    component.RenderLodFor(component.LodForLeader(wanted), member.polyte);
            });
        if (auto pushed = lodMembers_.TryPushBack(member); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void RenderSceneSubsystem::KeepToldPreloads(ObjectHandle leader, int32 renderLod,
                                            int32 told) noexcept {
    KeepToldPreload(leader, renderLod);
    (void)world_->With<SkinnedMeshComponent>(leader, [&](SkinnedMeshComponent& component) noexcept {
        for (const ObjectHandle follower : component.FollowerPoseComponents()) {
            const Result<int32> lod = world_->With<SkinnedMeshComponent>(
                follower, [told](SkinnedMeshComponent& mesh) noexcept {
                    return mesh.FollowsLeaderLod() ? mesh.RenderLodFor(mesh.LodForLeader(told),
                                                                       mesh.DrawsPolyteFromRender())
                                                   : NoMeshLod;
                });
            if (lod && lod.Value() != NoMeshLod) {
                KeepToldPreload(follower, lod.Value());
            }
        }
    });
}

bool RenderSceneSubsystem::DecideSkinnedPolyte(ObjectHandle component) noexcept {
    const render::RenderPolyteUse use = connection_->PolyteUseOf(*this);
    const Result<bool> supported =
        world_->With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent& mesh) noexcept {
            // 고정 LOD와 최소 LOD는 RenderLodFor가 본다. 여기서 함께 보면 고정을 풀 때 고른 LOD를
            // 한 번 거쳐 LOD 0으로 돌아온다.
            return mesh.HasPolyte() && !mesh.DisallowsNanite() && !mesh.ForcesDisableNanite();
        });
    if (!use.drawsSkinned || !lodViewsDrawPolyte_ || !supported || !supported.Value()) {
        return false;
    }

    const RenderMeshKey mesh = SkinnedMeshKeyOf(component, 0);
    if (IsPolyteStillBlocked(component, mesh, use.allowsMasked)) {
        return false;
    }

    MeshRenderInfo info;
    if (!connection_->FindMesh(mesh, info)) {
        return true;
    }

    const bool failed =
        info.state == MeshRenderState::Failed || info.state == MeshRenderState::Empty;
    if (failed || (info.desc != nullptr && info.desc->polyte == nullptr)) {
        BlockSkinnedPolyte(component, mesh, SceneMaterialRef{}, 0);
        return false;
    }

    if (info.desc == nullptr) {
        return true;
    }

    SceneMaterialRef blocking;
    uint32 blockingSlot = 0;
    (void)world_->With<SkinnedMeshComponent>(component, [&](SkinnedMeshComponent& value) noexcept {
        for (const uint32 slot : info.sectionMaterialIndices) {
            const SceneMaterialRef material = value.RenderMaterial(slot);
            MaterialRenderInfo materialInfo;
            if (!material.IsNull() &&
                connection_->FindMaterial(PolyteMaterialOf(material), materialInfo) &&
                BlocksPolyte(materialInfo, use.allowsMasked)) {
                blocking = material;
                blockingSlot = slot;
                return;
            }
        }
    });
    if (blocking.IsNull()) {
        return true;
    }

    BlockSkinnedPolyte(component, mesh, blocking, blockingSlot);
    return false;
}

bool RenderSceneSubsystem::IsPolyteStillBlocked(ObjectHandle component, const RenderMeshKey& mesh,
                                                bool allowsMasked) noexcept {
    SkinnedPolyteBlocker* blocker = polyteBlockers_.Find(component);
    if (blocker == nullptr) {
        return false;
    }

    bool blocks = blocker->mesh == mesh;
    if (blocks && !blocker->material.IsNull()) {
        MaterialRenderInfo info;
        const Result<bool> used = world_->With<SkinnedMeshComponent>(
            component, [blocker](SkinnedMeshComponent& value) noexcept {
                return value.RenderMaterial(blocker->slot) == blocker->material;
            });
        blocks = used && used.Value() &&
                 PolyteOverrideOf(blocker->material) == blocker->polyteOverride &&
                 connection_->FindMaterial(PolyteMaterialOf(blocker->material), info) &&
                 BlocksPolyte(info, allowsMasked);
    }

    if (blocks) {
        blocker->serial = lodSerial_;
        return true;
    }

    ReleasePolyteBlocker(*blocker);
    (void)polyteBlockers_.Erase(component);
    return false;
}

void RenderSceneSubsystem::BlockSkinnedPolyte(ObjectHandle component, const RenderMeshKey& mesh,
                                              const SceneMaterialRef& material,
                                              uint32 slot) noexcept {
    SkinnedPolyteBlocker blocker;
    blocker.mesh = mesh;
    blocker.slot = slot;
    blocker.serial = lodSerial_;
    if (!material.IsNull()) {
        if (auto used = connection_->UseMaterial(material, MaterialUserKind::Measured); !used) {
            ReportLodFailure(component, used.Error());
            return;
        }

        blocker.material = material;
        // 어느 쪽이 막든 둘 다 잡는다. 원래 머티리얼을 놓으면 대체가 무엇인지 알 수 없고, 대체를
        // 놓으면 로드하지 못했다는 것을 알 수 없다.
        if (const SceneMaterialRef polyteOverride = PolyteOverrideOf(material);
            !polyteOverride.IsNull()) {
            if (auto used = connection_->UseMaterial(polyteOverride, MaterialUserKind::Measured);
                !used) {
                ReleasePolyteBlocker(blocker);
                ReportLodFailure(component, used.Error());
                return;
            }

            blocker.polyteOverride = polyteOverride;
        }
    }

    if (auto added = polyteBlockers_.Insert(component, blocker); !added) {
        ReleasePolyteBlocker(blocker);
        ReportLodFailure(component, added.Error());
    }
}

void RenderSceneSubsystem::ReleasePolyteBlocker(SkinnedPolyteBlocker& blocker) noexcept {
    ReleasePreloadMaterial(blocker.material);
    ReleasePreloadMaterial(blocker.polyteOverride);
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
        // 컴포넌트가 이미 바꿨으므로 준비한 것은 곧 쓰인다. 더 요청하지 않는다.
        preload->serial = lodSerial_;
        preload->awaitsPrepare = false;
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
        preload.textureWaitFrames = 0;
    }

    preload.serial = lodSerial_;
    preload.awaitsPrepare = false;
    if (preload.failed) {
        return false;
    }

    if (!preload.meshUsed) {
        auto used = connection_->UseMesh(mesh, MeshLeaseOf(component));
        if (!used) {
            ReportLodFailure(component, used.Error());
            return false;
        }

        preload.meshId = used.Value();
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
        if (!IsPreloadMaterialReady(material)) {
            return false;
        }
    }

    // 대체는 원래 머티리얼이 준비된 뒤에 안다.
    if (!UsePreloadOverrides(component, info, preload)) {
        return false;
    }

    for (const SceneMaterialRef& material : preload.polyteOverrides) {
        if (!IsPreloadMaterialReady(material)) {
            return false;
        }
    }

    return !AwaitsPreloadTextures(component, preload) && !AwaitsPreloadPrepare(component, preload);
}

bool RenderSceneSubsystem::AwaitsPreloadPrepare(ObjectHandle component,
                                                SkinnedLodPreload& preload) noexcept {
    // 렌더러에 행이 없으면 끊길 그림이 없다. view가 없으면 렌더러가 준비를 판정하지 않는다.
    const Primitive* drawn = DrawnPrimitiveOf(component);
    if (lodViews_.IsEmpty() || drawn == nullptr || !drawn->addSent) {
        preload.meshPrepare.Cancel();
        return false;
    }

    // 렌더 상태를 새로 만들었으면 행도 새것이다.
    if (preload.prepareRow != drawn->instance) {
        preload.meshPrepare.Cancel();
        preload.prepareRow = drawn->instance;
    }

    preload.awaitsPrepare = true;
    preload.meshPrepare.Settle();
    return !preload.meshPrepare.IsDone();
}

render::RenderMaterialId
RenderSceneSubsystem::PreloadMaterialId(const SceneMaterialRef& material) const noexcept {
    MaterialRenderInfo info;
    const bool isUsable = !material.IsNull() && connection_->FindMaterial(material, info) &&
                          info.state != MaterialRenderState::Failed;
    return isUsable ? connection_->MaterialIdOf(material) : render::RenderMaterialId{};
}

bool RenderSceneSubsystem::IsPreloadSendable(const SkinnedLodPreload& preload) const noexcept {
    if (!connection_->IsMeshSendable(preload.mesh)) {
        return false;
    }

    for (const SceneMaterialRef& material : preload.materials) {
        if (!PreloadMaterialId(material).IsNull() && !connection_->IsMaterialSendable(material)) {
            return false;
        }
    }

    return true;
}

bool RenderSceneSubsystem::UsePreloadMaterials(ObjectHandle component, const MeshRenderInfo& info,
                                               SkinnedLodPreload& preload) noexcept {
    const Span<const uint32> slots = info.sectionMaterialIndices;
    if (preload.materials.Size() != slots.Size()) {
        preload.meshPrepare.Cancel();
    }

    for (usize section = slots.Size(); section < preload.materials.Size(); ++section) {
        ReleasePreloadMaterial(preload.materials[section]);
    }

    preload.textures.usesDirty =
        preload.textures.usesDirty || preload.materials.Size() != slots.Size();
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

            // 렌더러는 기다리는 요청의 머티리얼을 쥐고 있다. 놓기 전에 거둔다.
            preload.meshPrepare.Cancel();
            ReleasePreloadMaterial(held);
            if (auto used = connection_->UseMaterial(material, MaterialUserKind::Measured); !used) {
                error = used.Error();
                continue;
            }

            held = material;
            preload.textures.usesDirty = true;
        }
    });
    if (error != ErrorCode::None) {
        ReportLodFailure(component, error);
        return false;
    }

    return true;
}

bool RenderSceneSubsystem::UsePreloadOverrides(ObjectHandle component, const MeshRenderInfo& info,
                                               SkinnedLodPreload& preload) noexcept {
    const bool uses = UsesPolyteOverrides(component, render::RenderInstanceKind::SkinnedMesh, info);
    const usize sections = uses ? preload.materials.Size() : 0;
    for (usize section = sections; section < preload.polyteOverrides.Size(); ++section) {
        preload.textures.usesDirty =
            preload.textures.usesDirty || !preload.polyteOverrides[section].IsNull();
        ReleasePreloadMaterial(preload.polyteOverrides[section]);
    }

    if (auto resized = preload.polyteOverrides.TryResize(sections); !resized) {
        ReportLodFailure(component, resized.Error());
        return false;
    }

    for (usize section = 0; section < sections; ++section) {
        SceneMaterialRef& held = preload.polyteOverrides[section];
        const SceneMaterialRef next = PolyteOverrideOf(preload.materials[section]);
        if (held == next) {
            continue;
        }

        preload.textures.usesDirty = true;
        ReleasePreloadMaterial(held);
        if (next.IsNull()) {
            continue;
        }

        if (auto used = connection_->UseMaterial(next, MaterialUserKind::Measured); !used) {
            ReportLodFailure(component, used.Error());
            return false;
        }

        held = next;
    }

    return true;
}

bool RenderSceneSubsystem::IsPreloadMaterialReady(const SceneMaterialRef& material) const noexcept {
    if (material.IsNull()) {
        return true;
    }

    MaterialRenderInfo info;
    if (!connection_->FindMaterial(material, info)) {
        return false;
    }

    // 쓸 수 없는 머티리얼은 기다리지 않는다(section을 엔진 기본 머티리얼로 그린다).
    return info.state == MaterialRenderState::Failed ||
           (info.state == MaterialRenderState::Ready &&
            connection_->ShaderReadinessOf(material) != RenderSceneShaderReadiness::Waiting);
}

void RenderSceneSubsystem::ReleasePreloadMaterial(SceneMaterialRef& material) noexcept {
    if (!material.IsNull() && !releasedMaterials_.TryPushBack(material)) {
        connection_->UnuseMaterial(material, MaterialUserKind::Measured);
    }

    material = SceneMaterialRef{};
}

void RenderSceneSubsystem::ReleasePreload(SkinnedLodPreload& preload) noexcept {
    preload.meshPrepare.Cancel();
    preload.awaitsPrepare = false;
    for (SceneMaterialRef& material : preload.materials) {
        ReleasePreloadMaterial(material);
    }

    for (SceneMaterialRef& material : preload.polyteOverrides) {
        ReleasePreloadMaterial(material);
    }

    preload.materials.Clear();
    preload.polyteOverrides.Clear();
    ReleaseTextureUser(preload.textures);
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
    polyteBlockers_.ForEach([this](const ObjectHandle&, SkinnedPolyteBlocker& blocker) noexcept {
        ReleasePolyteBlocker(blocker);
    });
    polyteBlockers_.Clear();
    for (uint32 index = 0; index < static_cast<uint32>(primitives_.Size()); ++index) {
        meshLods_.Remove(index);
    }
}

} // namespace rocks
