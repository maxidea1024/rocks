#include "RenderMaterialHoldList.h"

#include <Core/Diagnostics/Log.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneShaderReadiness.h>

namespace rocks::detail {

namespace {

constexpr LogCategory LogMaterialHold{"WorldIntegration.MaterialHold"};
constexpr StringView DeviceLostReason = "the graphics device was lost";

} // namespace

RenderMaterialHoldList::RenderMaterialHoldList(Allocator& allocator,
                                               RuntimeMaterialStore& runtimeMaterials) noexcept
    : runtimeMaterials_(runtimeMaterials), entries_(allocator) {
}

Result<SlotHandle> RenderMaterialHoldList::Add(const SceneMaterialRef& material) noexcept {
    auto added = entries_.TryEmplace();
    if (!added) {
        return added;
    }

    if (material.IsRuntime()) {
        if (auto used = runtimeMaterials_.AddUser(material.runtime); !used) {
            (void)entries_.TryRemove(added.Value());
            return Result<SlotHandle>::Failure(used.Error());
        }
    }

    Entry& entry = entries_[added.Value()];
    entry.material = material;
    if (isDeviceLost_) {
        Fail(entry, ErrorCode::Destroyed, DeviceLostReason);
    } else if (!isAttached_) {
        entry.status.state = RenderMaterialHoldState::NoRenderer;
    }

    return added;
}

void RenderMaterialHoldList::Release(SlotHandle hold) noexcept {
    Entry* entry = entries_.Find(hold);
    if (entry == nullptr) {
        return;
    }

    if (entry->isUsed) {
        entry->isReleased = true;
    } else {
        Drop(hold);
    }
}

RenderMaterialHoldStatus RenderMaterialHoldList::StatusOf(SlotHandle hold) const noexcept {
    const Entry* entry = entries_.Find(hold);
    return entry != nullptr ? entry->status
                            : RenderMaterialHoldStatus{RenderMaterialHoldState::Empty};
}

void RenderMaterialHoldList::Attach() noexcept {
    isAttached_ = true;
    isDeviceLost_ = false;
    for (usize index = 0; index < entries_.SlotCount(); ++index) {
        if (Entry* entry = entries_.FindAt(index)) {
            entry->status = RenderMaterialHoldStatus{};
        }
    }
}

void RenderMaterialHoldList::Detach(RenderSceneConnection& connection) noexcept {
    isAttached_ = false;
    isDeviceLost_ = false;
    for (usize index = 0; index < entries_.SlotCount(); ++index) {
        Entry* entry = entries_.FindAt(index);
        if (entry == nullptr) {
            continue;
        }

        UnuseAll(connection, *entry);
        entry->status = RenderMaterialHoldStatus{RenderMaterialHoldState::NoRenderer};
        if (entry->isReleased) {
            Drop(entries_.HandleAt(index));
        }
    }
}

void RenderMaterialHoldList::LoseDevice() noexcept {
    isDeviceLost_ = true;
    for (usize index = 0; index < entries_.SlotCount(); ++index) {
        Entry* entry = entries_.FindAt(index);
        if (entry != nullptr && !entry->isReleased) {
            Fail(*entry, ErrorCode::Destroyed, DeviceLostReason);
        }
    }
}

void RenderMaterialHoldList::Close() noexcept {
    for (usize index = 0; index < entries_.SlotCount(); ++index) {
        if (entries_.IsOccupiedAt(index)) {
            Drop(entries_.HandleAt(index));
        }
    }
}

void RenderMaterialHoldList::Acquire(RenderSceneConnection& connection) noexcept {
    for (usize index = 0; index < entries_.SlotCount(); ++index) {
        Entry* entry = entries_.FindAt(index);
        // 거부된 요청은 다른 연결이 붙을 때까지 다시 하지 않는다.
        if (entry == nullptr || entry->isUsed ||
            entry->status.state == RenderMaterialHoldState::Failed) {
            continue;
        }

        auto used = connection.UseMaterial(entry->material, MaterialUserKind::Unmeasured);
        entry->isUsed = used.IsOk();
        if (!used) {
            Fail(*entry, used.Error(), "it could not be requested");
        }
    }
}

void RenderMaterialHoldList::FinishPrepare(RenderSceneConnection& connection,
                                           bool usesPolyteOverrides) noexcept {
    for (usize index = 0; index < entries_.SlotCount(); ++index) {
        Entry* entry = entries_.FindAt(index);
        if (entry != nullptr && entry->isUsed && !entry->isReleased) {
            SetPolyteOverride(connection, *entry,
                              usesPolyteOverrides ? connection.PolyteOverrideOf(entry->material)
                                                  : SceneMaterialRef{});
        }
    }

    // 놓는 것은 모두 잡은 뒤에 한다. 놓는 항목의 머티리얼을 뒤 항목이 대체로 잡을 수 있다.
    for (usize index = 0; index < entries_.SlotCount(); ++index) {
        Entry* entry = entries_.FindAt(index);
        if (entry != nullptr && entry->isUsed && entry->isReleased) {
            UnuseAll(connection, *entry);
            Drop(entries_.HandleAt(index));
        }
    }
}

void RenderMaterialHoldList::Judge(RenderSceneConnection& connection) noexcept {
    if (isDeviceLost_) {
        return;
    }

    for (usize index = 0; index < entries_.SlotCount(); ++index) {
        Entry* entry = entries_.FindAt(index);
        if (entry == nullptr || !entry->isUsed) {
            continue;
        }

        connection.RequireFullTextures(entry->material);
        if (entry->usesPolyteOverride) {
            connection.RequireFullTextures(entry->polyteOverride);
        }

        const RenderMaterialHoldStatus status = JudgeEntry(connection, *entry);
        if (status.state == RenderMaterialHoldState::Failed) {
            const bool lacksShaders =
                IsRenderSceneShaderFatal(connection.ShaderReadinessOf(entry->material));
            Fail(*entry, status.error,
                 lacksShaders ? StringView("its shaders could not be provided")
                              : StringView("it could not be loaded"));
        } else {
            entry->status = status;
        }
    }
}

void RenderMaterialHoldList::Drop(SlotHandle hold) noexcept {
    const SceneMaterialRef material = entries_[hold].material;
    (void)entries_.TryRemove(hold);
    if (material.IsRuntime()) {
        (void)runtimeMaterials_.Release(material.runtime);
    }
}

void RenderMaterialHoldList::UnuseAll(RenderSceneConnection& connection, Entry& entry) noexcept {
    SetPolyteOverride(connection, entry, SceneMaterialRef{});
    if (entry.isUsed) {
        connection.UnuseMaterial(entry.material, MaterialUserKind::Unmeasured);
        entry.isUsed = false;
    }
}

void RenderMaterialHoldList::SetPolyteOverride(RenderSceneConnection& connection, Entry& entry,
                                               const SceneMaterialRef& next) noexcept {
    // 거부된 요청은 메시처럼 프레임마다 다시 한다.
    if (entry.polyteOverride == next && (entry.usesPolyteOverride || next.IsNull())) {
        return;
    }

    // 새것을 잡은 다음 앞의 것을 놓는다.
    const SceneMaterialRef before = entry.polyteOverride;
    const bool usedBefore = entry.usesPolyteOverride;
    entry.polyteOverride = next;
    entry.usesPolyteOverride =
        !next.IsNull() && connection.UseMaterial(next, MaterialUserKind::Unmeasured).IsOk();
    if (usedBefore) {
        connection.UnuseMaterial(before, MaterialUserKind::Unmeasured);
    }
}

RenderMaterialHoldStatus RenderMaterialHoldList::JudgeEntry(RenderSceneConnection& connection,
                                                            const Entry& entry) noexcept {
    RenderMaterialHoldStatus status = connection.JudgeHeldMaterial(entry.material);
    if (status.state != RenderMaterialHoldState::Ready || entry.polyteOverride.IsNull()) {
        return status;
    }

    // 대신 쓸 머티리얼을 읽지 못하면 메시는 원래 머티리얼로 그린다. 셰이더만 실패하면 메시가
    // 대체를 그대로 쓴다. 어느 쪽이든 더 기다릴 것이 없으므로 준비된 것으로 보고 알린다.
    const RenderMaterialHoldStatus polyte =
        entry.usesPolyteOverride
            ? connection.JudgeHeldMaterial(entry.polyteOverride)
            : RenderMaterialHoldStatus{RenderMaterialHoldState::Failed, ErrorCode::NotFound};
    if (polyte.state == RenderMaterialHoldState::Loading) {
        return polyte;
    }

    if (polyte.error != ErrorCode::None) {
        status.error = ErrorCode::DependencyFailed;
    }

    return status;
}

void RenderMaterialHoldList::Fail(Entry& entry, ErrorCode error, StringView reason) noexcept {
    const bool wasFailed = entry.status.state == RenderMaterialHoldState::Failed;
    entry.status = RenderMaterialHoldStatus{RenderMaterialHoldState::Failed, error};
    if (wasFailed || entry.isReleased) {
        return;
    }

    const RuntimeMaterialStore::Record* record =
        entry.material.IsRuntime() ? runtimeMaterials_.Find(entry.material.runtime) : nullptr;
    Log::Warning(LogMaterialHold, "The held material {Asset} cannot be drawn: {Reason} ({Error})",
                 record != nullptr ? record->parent : entry.material.asset, reason,
                 ErrorCodeName(error));
}

} // namespace rocks::detail
