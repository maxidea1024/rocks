#include <WorldIntegration/Materials/DynamicRenderMaterial.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialParameterCopy.h>

namespace rocks {

namespace {

constexpr LogCategory LogDynamicMaterial{"WorldIntegration.Materials"};

} // namespace

DynamicRenderMaterial::DynamicRenderMaterial(Allocator& allocator, AssetId parent) noexcept
    : allocator_(allocator), parent_(parent), tables_(allocator), reported_(allocator) {
}

Result<void> DynamicRenderMaterial::Apply(const render::RenderMaterialDesc& parent,
                                          const DynamicMaterialValues& values) noexcept {
    if (!instance_.HasValue()) {
        auto made = material::DynamicMaterialInstance::TryCreate(
            parent.parameters, parent.referencedTextureCount,
            parent.referencedSparseVolumeTextureCount, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        instance_ = Move(made.Value());
    }

    material::DynamicMaterialInstance& instance = instance_.Value();
    for (const DynamicMaterialValue& entry : values.Values()) {
        auto slot = instance.FindSlot(entry.name);
        Result<void> set = slot ? (entry.isVector ? instance.SetVector(slot.Value(), entry.value)
                                                  : instance.SetScalar(slot.Value(), entry.value.r))
                                : Result<void>::Failure(slot.Error());
        if (set) {
            continue;
        }

        bool known = false;
        for (const Name& name : reported_) {
            known = known || name == entry.name;
        }

        if (!known) {
            // 기록하지 못하면(할당 실패) 다음에 한 번 더 알릴 뿐이다.
            (void)reported_.TryPushBack(entry.name);
            Log::Warning(LogDynamicMaterial,
                         "Material {Asset} has no {Kind} parameter with the name a dynamic "
                         "instance sets ({Error}); the value is ignored",
                         parent_, entry.isVector ? "vector" : "scalar", ErrorCodeName(set.Error()));
        }
    }

    return Result<void>::Success();
}

void DynamicRenderMaterial::Rebind() noexcept {
    instance_.Reset();
    reported_.Clear();
    ++layout_;
}

Result<Span<const material::MaterialParameterInfo>> DynamicRenderMaterial::BeginSend() noexcept {
    using Sent = Result<Span<const material::MaterialParameterInfo>>;
    if (!instance_.HasValue() || sending_ != NoTable) {
        return Sent::Failure(ErrorCode::NotReady);
    }

    const Span<const material::MaterialParameterInfo> source = instance_.Value().Parameters();
    usize index = 0;
    while (index < tables_.Size() && tables_[index].busy) {
        ++index;
    }

    const bool added = index == tables_.Size();
    if (added || tables_[index].layout != layout_) {
        auto copied = material::TryCopyMaterialParameters(source, allocator_);
        if (!copied) {
            return Sent::Failure(copied.Error());
        }

        if (added) {
            if (auto made = tables_.TryEmplaceBack(allocator_); !made) {
                return Sent::Failure(made.Error());
            }
        }

        tables_[index].parameters = Move(copied.Value());
        tables_[index].layout = layout_;
    }

    // 같은 판의 표는 모양이 같으므로 바뀔 수 있는 값만 옮긴다.
    Table& table = tables_[index];
    for (usize slot = 0; slot < source.Size(); ++slot) {
        for (usize component = 0; component < material::MaterialParameterComponents; ++component) {
            table.parameters[slot].defaults[component] = source[slot].defaults[component];
        }

        table.parameters[slot].texture = source[slot].texture;
    }

    table.busy = true;
    sending_ = index;
    sendingVersion_ = instance_.Value().Version();
    return Sent::Success(table.parameters.View());
}

void DynamicRenderMaterial::EndSend(bool accepted, const render::LaneMarker* marker) noexcept {
    if (sending_ == NoTable) {
        return;
    }

    if (!accepted) {
        tables_[sending_].busy = false;
        sending_ = NoTable;
        return;
    }

    if (current_ != NoTable) {
        Table& previous = tables_[current_];
        previous.waits = marker != nullptr;
        previous.busy = previous.waits;
        if (marker != nullptr) {
            previous.marker = *marker;
        }
    }

    current_ = sending_;
    sending_ = NoTable;
    sentVersion_ = sendingVersion_;
}

void DynamicRenderMaterial::Recycle(const render::RenderLane& lane) noexcept {
    for (Table& table : tables_) {
        if (table.waits && lane.IsReached(table.marker)) {
            table.waits = false;
            table.busy = false;
        }
    }
}

} // namespace rocks
