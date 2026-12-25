#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// 장면 연결의 동적 머티리얼 인스턴스다(Docs/Design/MaterialSystem 9.6절 "월드 메시 컴포넌트의 동적
// 인스턴스"). 셰이더 산출물·텍스처·profile·SVT는 parent 에셋의 공유 머티리얼이 살리고, 여기서는
// 파라미터 값만 따로 보낸다.
namespace rocks {

namespace {

constexpr LogCategory LogRenderDynamicMaterial{"WorldIntegration.RenderScene"};

// dynamicMaterials_의 key다. index는 렌더 lane이 옛 값 표를 다 읽기 전에 다시 쓰이므로
// generation까지 넣는다: 놓는 중인 항목과 새 항목이 함께 산다.
uint64 KeyOf(SlotHandle slot) noexcept {
    return (static_cast<uint64>(slot.index) << 32) | slot.generation;
}

} // namespace

Result<render::RenderMaterialId>
RenderSceneConnection::UseDynamicMaterial(AssetId parent) noexcept {
    using Used = Result<render::RenderMaterialId>;
    if (parent.IsNull()) {
        return Used::Failure(ErrorCode::InvalidArgument);
    }

    if (auto used = UseMaterial(parent); !used) {
        return used;
    }

    auto slot = Allocate(materialSlots_);
    if (!slot) {
        UnuseMaterial(parent);
        return Used::Failure(slot.Error());
    }

    auto made = UniquePtr<DynamicMaterial>::TryMake(allocator_, allocator_, parent);
    if (!made) {
        Free(materialSlots_, slot.Value());
        UnuseMaterial(parent);
        return Used::Failure(made.Error());
    }

    made.Value()->slot = slot.Value();
    if (auto inserted = dynamicMaterials_.Insert(KeyOf(slot.Value()), Move(made.Value()));
        !inserted) {
        Free(materialSlots_, slot.Value());
        UnuseMaterial(parent);
        return Used::Failure(inserted.Error());
    }

    return Used::Success(render::RenderMaterialId{slot.Value()});
}

void RenderSceneConnection::UnuseDynamicMaterial(render::RenderMaterialId id) noexcept {
    if (buildOpen_) {
        Log::Fatal(LogRenderDynamicMaterial,
                   "A dynamic render material was released between BuildFrame and Commit");
    }

    UniquePtr<DynamicMaterial>* found = dynamicMaterials_.Find(KeyOf(id.slot));
    if (found == nullptr || (*found)->released) {
        return;
    }

    DynamicMaterial& entry = **found;
    const AssetId parent = entry.material.Parent();
    if (!entry.added) {
        // 렌더러에 보낸 적이 없다 — 바로 놓는다.
        Free(materialSlots_, entry.slot);
        EraseDynamicMaterial(id.slot);
    } else {
        entry.released = true;
        Retiring retiring;
        retiring.kind = RetiringKind::DynamicMaterial;
        retiring.slot = entry.slot;
        retiring.removeNeeded = true;
        if (!releases_.TryPushBack(retiring)) {
            Log::Fatal(LogRenderDynamicMaterial, "Render scene could not queue a resource removal");
        }
    }

    // parent의 제거는 이 인스턴스의 제거와 같은 packet이거나 그 뒤다. 산출물은 그 packet의 마커
    // 뒤에 놓인다.
    UnuseMaterial(parent);
}

Result<bool>
RenderSceneConnection::ApplyDynamicMaterial(render::RenderMaterialId id,
                                            const DynamicMaterialValues& values) noexcept {
    UniquePtr<DynamicMaterial>* found = dynamicMaterials_.Find(KeyOf(id.slot));
    if (found == nullptr || (*found)->released) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    DynamicRenderMaterial& material = (*found)->material;
    MaterialRenderInfo info;
    if (!resources_.FindMaterial(material.Parent(), info) ||
        info.state != MaterialRenderState::Ready || info.desc == nullptr) {
        return Result<bool>::Success(false);
    }

    if (auto applied = material.Apply(*info.desc, values); !applied) {
        return Result<bool>::Failure(applied.Error());
    }

    return Result<bool>::Success(true);
}

bool RenderSceneConnection::IsDynamicMaterialSendable(render::RenderMaterialId id) const noexcept {
    const UniquePtr<DynamicMaterial>* found = dynamicMaterials_.Find(KeyOf(id.slot));
    return found != nullptr && ((*found)->added || (*found)->addInFlight);
}

void RenderSceneConnection::EraseDynamicMaterial(SlotHandle slot) noexcept {
    (void)dynamicMaterials_.Erase(KeyOf(slot));
}

uint32 RenderSceneConnection::LiveDynamicMaterials() const noexcept {
    uint32 live = 0;
    dynamicMaterials_.ForEach(
        [&live](const uint64&, const UniquePtr<DynamicMaterial>& entry) noexcept {
            live += entry->released ? 0u : 1u;
        });
    return live;
}

void RenderSceneConnection::RenewDynamicMaterials(AssetId parent, bool rebind) noexcept {
    dynamicMaterials_.ForEach([&](const uint64&, UniquePtr<DynamicMaterial>& entry) noexcept {
        if (entry->released || entry->material.Parent() != parent) {
            return;
        }

        entry->replaceNeeded = entry->added;
        if (rebind) {
            entry->material.Rebind();
        }
    });
}

void RenderSceneConnection::ScheduleDynamicMaterials(usize& adds, usize& replaces,
                                                     usize& updates) noexcept {
    dynamicMaterials_.ForEach([&](const uint64&, UniquePtr<DynamicMaterial>& entry) noexcept {
        if (entry->released || !entry->material.IsReady()) {
            return;
        }

        // parent가 교체를 기다리면 렌더러에는 옛 판이 있다. 새 기술을 먼저 보내지 않는다.
        const Shared* parent = materials_.Find(entry->material.Parent());
        if (parent == nullptr || !(parent->added || parent->addInFlight) ||
            (parent->replaceNeeded && !parent->replaceInFlight)) {
            return;
        }

        entry->addInFlight = !entry->added;
        entry->replaceInFlight = entry->added && entry->replaceNeeded;
        entry->updateInFlight =
            entry->added && !entry->replaceNeeded && entry->material.NeedsUpdate();
        adds += entry->addInFlight ? 1u : 0u;
        replaces += entry->replaceInFlight ? 1u : 0u;
        updates += entry->updateInFlight ? 1u : 0u;
    });
}

Result<void>
RenderSceneConnection::FillDynamicMaterials(FrameArena& arena, Span<render::RenderMaterialAdd> adds,
                                            Span<render::RenderMaterialAdd> replaces,
                                            Span<render::RenderMaterialUpdate> updates) noexcept {
    usize add = 0;
    usize replace = 0;
    usize update = 0;
    Result<void> filled = Result<void>::Success();
    dynamicMaterials_.ForEach([&](const uint64&, UniquePtr<DynamicMaterial>& entry) noexcept {
        if (!filled || !(entry->addInFlight || entry->replaceInFlight || entry->updateInFlight)) {
            return;
        }

        const AssetId parent = entry->material.Parent();
        MaterialRenderInfo info;
        if (!resources_.FindMaterial(parent, info) || info.desc == nullptr) {
            filled = Result<void>::Failure(ErrorCode::NotFound);
            return;
        }

        auto parameters = entry->material.BeginSend();
        if (!parameters) {
            filled = Result<void>::Failure(parameters.Error());
            return;
        }

        render::RenderMaterialDesc desc = *info.desc;
        desc.parameters = parameters.Value();
        filled = CopyTextures(arena, desc);
        if (filled) {
            filled = FillProfileIds(arena, parent, desc);
        }

        if (filled) {
            filled = FillSparseVolumeIds(arena, parent, desc);
        }

        if (!filled) {
            return;
        }

        const render::RenderMaterialId id{entry->slot};
        if (entry->addInFlight) {
            adds[add++] = render::RenderMaterialAdd{id, desc};
            return;
        }

        if (entry->replaceInFlight) {
            replaces[replace++] = render::RenderMaterialAdd{id, desc};
            return;
        }

        updates[update++] = render::MakeRenderMaterialUpdate(id, desc);
    });
    return filled;
}

void RenderSceneConnection::CommitDynamicMaterials(bool accepted) noexcept {
    bool sent = false;
    dynamicMaterials_.ForEach([&](const uint64&, UniquePtr<DynamicMaterial>& entry) noexcept {
        sent = sent || entry->material.IsSending();
    });
    // 앞서 보낸 표는 이 packet이 렌더 lane을 지난 뒤에 다시 쓴다.
    Result<render::LaneMarker> marker =
        sent && accepted ? lane_.PostMarker()
                         : Result<render::LaneMarker>::Failure(ErrorCode::NotFound);
    dynamicMaterials_.ForEach([&](const uint64&, UniquePtr<DynamicMaterial>& entry) noexcept {
        entry->added = entry->added || (accepted && entry->addInFlight);
        entry->addInFlight = false;
        entry->replaceNeeded = entry->replaceNeeded && !(accepted && entry->replaceInFlight);
        entry->replaceInFlight = false;
        entry->updateInFlight = false;
        entry->material.EndSend(accepted, marker ? &marker.Value() : nullptr);
    });
}

} // namespace rocks
