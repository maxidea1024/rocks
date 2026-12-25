#include <WorldIntegration/Rendering/RenderSceneConnection.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Materials/SceneMaterialInstance.h>

#include "SceneMaterialRecord.h"

// 장면 연결의 동적 머티리얼이다(Docs/Design/UiToolkit 53.11.7절 UH6e1): 인스턴스마다 렌더 머티리얼
// 하나를 더하고, 값이 바뀌면 다음 packet에 갱신 하나를 싣는다. profile·SVT·후처리 속성은 부모의
// 것을 그대로 쓴다(부모 사용자를 하나 잡는다).
namespace rocks {

namespace {

constexpr LogCategory LogRenderSceneInstances{"WorldIntegration.RenderScene"};

} // namespace

Result<render::RenderMaterialId> RenderSceneConnection::UseMaterialInstance(
    const SharedPtr<SceneMaterialInstance>& instance) noexcept {
    using Used = Result<render::RenderMaterialId>;
    if (!instance) {
        return Used::Failure(ErrorCode::InvalidArgument);
    }

    if (SharedPtr<SceneMaterialRecord>* existing = materialInstances_.Find(instance.Get())) {
        ++(*existing)->users;
        return Used::Success(render::RenderMaterialId{(*existing)->Slot()});
    }

    if (auto parent = UseMaterial(instance->Parent()); !parent) {
        return parent;
    }

    auto slot = Allocate(materialSlots_);
    if (!slot) {
        UnuseMaterial(instance->Parent());
        return Used::Failure(slot.Error());
    }

    auto record =
        SharedPtr<SceneMaterialRecord>::TryMake(allocator_, allocator_, instance, slot.Value());
    ErrorCode error = record ? ErrorCode::None : record.Error();
    if (record) {
        record.Value()->users = 1;
        const SceneMaterialInstance* const key = instance.Get();
        if (auto inserted = materialInstances_.Insert(key, record.Value()); !inserted) {
            error = inserted.Error();
        }
    }

    if (error != ErrorCode::None) {
        Free(materialSlots_, slot.Value());
        UnuseMaterial(instance->Parent());
        return Used::Failure(error);
    }

    return Used::Success(render::RenderMaterialId{slot.Value()});
}

void RenderSceneConnection::UnuseMaterialInstance(const SceneMaterialInstance& instance) noexcept {
    // BuildFrame과 Commit 사이에는 게임 코드가 돌지 않는다(Unuse와 같은 계약).
    if (buildOpen_) {
        Log::Fatal(LogRenderSceneInstances,
                   "A material instance was released between BuildFrame and Commit");
    }

    // 사용자가 0이 된 기록은 다음 BuildFrame이 지운다(RetireUnusedMaterialInstances).
    if (SharedPtr<SceneMaterialRecord>* found = materialInstances_.Find(&instance)) {
        --(*found)->users;
    }
}

void RenderSceneConnection::RetireUnusedMaterialInstances() noexcept {
    (void)materialInstances_.EraseIf(
        [this](const SceneMaterialInstance* const&,
               const SharedPtr<SceneMaterialRecord>& record) noexcept -> bool {
            if (record->users != 0) {
                return false;
            }

            if (record->added) {
                // 부모보다 먼저 넣는다: 제거 목록은 이 순서로 실린다.
                Retiring entry;
                entry.kind = RetiringKind::MaterialInstance;
                entry.slot = record->Slot();
                entry.removeNeeded = true;
                entry.instance = record;
                if (!releases_.TryPushBack(entry)) {
                    Log::Fatal(LogRenderSceneInstances,
                               "Render scene could not queue a material instance removal");
                }
            } else {
                // 렌더러에 보낸 적이 없다 — 바로 놓는다.
                Free(materialSlots_, record->Slot());
            }

            record->ReleaseTextures(*this);
            UnuseMaterial(record->Instance().Parent());
            return true;
        });
}

render::RenderMaterialId
RenderSceneConnection::MaterialInstanceIdOf(const SceneMaterialInstance& instance) const noexcept {
    const SharedPtr<SceneMaterialRecord>* record = materialInstances_.Find(&instance);
    return record != nullptr ? render::RenderMaterialId{(*record)->Slot()}
                             : render::RenderMaterialId{};
}

bool RenderSceneConnection::IsMaterialInstanceUsed(
    const SceneMaterialInstance& instance) const noexcept {
    const SharedPtr<SceneMaterialRecord>* record = materialInstances_.Find(&instance);
    return record != nullptr && (*record)->users != 0;
}

bool RenderSceneConnection::IsMaterialInstanceSendable(
    const SceneMaterialInstance& instance) const noexcept {
    const SharedPtr<SceneMaterialRecord>* record = materialInstances_.Find(&instance);
    return record != nullptr && ((*record)->added || (*record)->addInFlight);
}

void RenderSceneConnection::NoteMaterialInstancesRefreshed(
    const RenderResourceSwap& swap) noexcept {
    for (const AssetId parent : swap.materials) {
        NoteParentChanged(parent);
    }

    for (const AssetId parent : swap.refilledMaterials) {
        NoteParentChanged(parent);
    }

    if (!swap.textures.IsEmpty()) {
        materialInstances_.ForEach([&](const SceneMaterialInstance* const&,
                                       SharedPtr<SceneMaterialRecord>& record) noexcept {
            record->NoteTexturesChanged(*this, swap.textures.View());
        });
    }
}

void RenderSceneConnection::NoteParentChanged(AssetId parent) noexcept {
    materialInstances_.ForEach([parent](const SceneMaterialInstance* const&,
                                        SharedPtr<SceneMaterialRecord>& record) noexcept {
        if (record->Instance().Parent() == parent) {
            record->NoteParentChanged();
        }
    });
}

bool RenderSceneConnection::HasPendingInstanceReplaces() const noexcept {
    bool pending = false;
    materialInstances_.ForEach([&pending](const SceneMaterialInstance* const&,
                                          const SharedPtr<SceneMaterialRecord>& record) noexcept {
        pending = pending || (record->replaceNeeded && !record->replaceInFlight);
    });
    return pending;
}

void RenderSceneConnection::PrepareMaterialInstances(usize& adds, usize& replaces,
                                                     usize& updates) noexcept {
    materialInstances_.ForEach(
        [&](const SceneMaterialInstance* const&, SharedPtr<SceneMaterialRecord>& entry) noexcept {
            SceneMaterialRecord& record = *entry;
            const AssetId parent = record.Instance().Parent();
            MaterialRenderInfo info;
            if (!IsMaterialSendable(parent) || !resources_.FindMaterial(parent, info) ||
                info.desc == nullptr) {
                return;
            }

            // 새 판 부모가 이번에 실리지 않으면 인스턴스도 옛 판에 둔다(부모의 새 profile·SVT id가
            // 아직 정해지지 않았다). 그동안 바뀐 값은 옛 판의 갱신으로 보낸다.
            const Shared& shared = *materials_.Find(parent);
            const bool waits = shared.replaceNeeded && !shared.replaceInFlight;
            if (waits && !record.CanSendOldParent()) {
                return;
            }

            record.sendsOldParent = waits;
            auto ready = waits ? Result<void>::Success() : record.AdoptParent(info);
            if (ready) {
                ready = record.Sync(*this, info);
            }

            const bool replace = record.replaceNeeded && !waits;
            const bool send = ready && (!record.added || replace || record.IsDirty());
            if (send) {
                ready = record.WriteTable(lane_);
            }

            if (!ready) {
                // 실패가 이어지면(메모리 등) 매 프레임 다시 시도하므로 인스턴스마다 한 번 알린다.
                if (!record.failureReported) {
                    record.failureReported = true;
                    Log::Error(LogRenderSceneInstances,
                               "Material instance of {Asset} could not prepare its parameters "
                               "({Error}); it is retried every frame",
                               parent, ErrorCodeName(ready.Error()));
                }

                return;
            }

            record.failureReported = false;
            record.addInFlight = send && !record.added;
            record.replaceInFlight = send && replace;
            record.updateInFlight = send && record.added && !replace;
            adds += record.addInFlight ? 1u : 0u;
            replaces += record.replaceInFlight ? 1u : 0u;
            updates += record.updateInFlight ? 1u : 0u;
        });
}

Result<void> RenderSceneConnection::FillMaterialInstances(
    FrameArena& arena, Span<render::RenderMaterialAdd> adds,
    Span<render::RenderMaterialAdd> replaces, Span<render::RenderMaterialUpdate> updates) noexcept {
    usize add = 0;
    usize replace = 0;
    usize update = 0;
    Result<void> filled = Result<void>::Success();
    materialInstances_.ForEach([&](const SceneMaterialInstance* const&,
                                   SharedPtr<SceneMaterialRecord>& entry) noexcept {
        SceneMaterialRecord& record = *entry;
        const AssetId parent = record.Instance().Parent();
        MaterialRenderInfo info;
        if (!filled || !(record.addInFlight || record.replaceInFlight || record.updateInFlight) ||
            !resources_.FindMaterial(parent, info)) {
            return;
        }

        render::RenderMaterialDesc desc;
        if (record.sendsOldParent) {
            record.OldParent().Fill(desc);
        } else {
            desc = *info.desc;
            filled = FillProfileIds(arena, parent, desc);
            if (filled) {
                filled = FillSparseVolumeIds(arena, parent, desc);
            }
        }

        if (filled) {
            filled = record.FillDesc(arena, desc);
        }

        if (filled) {
            filled = record.KeepParent(desc);
        }

        if (!filled) {
            return;
        }

        const render::RenderMaterialId id{record.Slot()};
        if (record.addInFlight) {
            adds[add++] = render::RenderMaterialAdd{id, desc};
            return;
        }

        if (record.replaceInFlight) {
            replaces[replace++] = render::RenderMaterialAdd{id, desc};
            return;
        }

        render::RenderMaterialUpdate& out = updates[update++];
        out.id = id;
        out.parameters = desc.parameters;
        out.textures = desc.textures;
        out.textureExtents = desc.textureExtents;
        out.subsurfaceProfiles = desc.subsurfaceProfiles;
        out.subsurfaceProfileOverride = desc.subsurfaceProfileOverride;
        out.toonProfiles = desc.toonProfiles;
        out.toonProfileOverride = desc.toonProfileOverride;
        out.sparseVolumeTextures = desc.sparseVolumeTextures;
        out.postProcess = desc.postProcess;
        out.userSceneTextureOverrides = desc.userSceneTextureOverrides;
        out.sceneColorTextureName = desc.sceneColorTextureName;
        out.maxWorldPositionOffset = desc.maxWorldPositionOffset;
    });
    return filled;
}

bool RenderSceneConnection::CommitMaterialInstances(bool accepted) noexcept {
    bool replaced = false;
    materialInstances_.ForEach(
        [&](const SceneMaterialInstance* const&, SharedPtr<SceneMaterialRecord>& entry) noexcept {
            replaced = entry->Commit(*this, accepted) || replaced;
        });
    return replaced;
}

void RenderSceneConnection::MarkMaterialInstanceTables(const render::LaneMarker* marker) noexcept {
    materialInstances_.ForEach(
        [marker](const SceneMaterialInstance* const&,
                 SharedPtr<SceneMaterialRecord>& entry) noexcept { entry->AttachMarker(marker); });
}

} // namespace rocks
