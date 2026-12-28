#include <Renderer/RenderVirtualTextureVolumeTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RendererLog.h>

// 장면의 가상 텍스처 볼륨 테이블이다(Docs/Design/VirtualTexture 5.3절).
namespace rocks::render {

namespace {

bool CoversVolume(const Vec3d& scale) noexcept {
    return scale.x > 0.0 && scale.y > 0.0 && scale.z > 0.0;
}

const VirtualTextureVolumeChoice* ChoiceOf(Span<const VirtualTextureVolumeChoice> choices,
                                           RenderVirtualTextureId texture) noexcept {
    for (const VirtualTextureVolumeChoice& choice : choices) {
        if (choice.texture == texture) {
            return &choice;
        }
    }

    return nullptr;
}

} // namespace

RenderVirtualTextureVolumeTable::RenderVirtualTextureVolumeTable(Allocator& allocator) noexcept
    : rows_(allocator), choices_(allocator), previousChoices_(allocator) {
}

const char*
RenderVirtualTextureVolumeTable::ValidateDesc(const RenderVirtualTextureVolumeDesc& desc) noexcept {
    if (desc.texture.IsNull()) {
        return "the virtual texture id is null";
    }

    if (desc.order == 0) {
        return "the registration order is 0";
    }

    if (!desc.localToWorld.IsValid()) {
        return "the transform is not finite or its rotation is not normalized";
    }

    if (desc.scalabilityGroup >= VirtualTextureScalabilityGroupCount &&
        desc.scalabilityGroup != NoVirtualTextureScalabilityGroup) {
        return "the scalability group is out of range";
    }

    if (CheckRuntimeVirtualTexture(desc.values) != RuntimeVirtualTextureIssue::None) {
        return "the virtual texture settings are out of range";
    }

    return nullptr;
}

Result<void> RenderVirtualTextureVolumeTable::Reserve(const SceneChangeList& changes) noexcept {
    usize count = rows_.Size();
    for (const RenderVirtualTextureVolumeAdd& add : changes.virtualTextureVolumeAdds) {
        const uint32 index = add.id.slot.index;
        if (!add.id.IsNull() && index < RenderIdIndexLimit && index + usize{1} > count) {
            count = index + usize{1};
        }
    }

    if (count == rows_.Size()) {
        return Result<void>::Success();
    }

    if (auto reserved = choices_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto reserved = previousChoices_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    return rows_.TryResize(count);
}

bool RenderVirtualTextureVolumeTable::IsLive(RenderVirtualTextureVolumeId id) const noexcept {
    return !id.IsNull() && IsRowAlive(id.slot.index) &&
           rows_[id.slot.index].generation == id.slot.generation;
}

const RenderVirtualTextureVolumeDesc*
RenderVirtualTextureVolumeTable::Find(RenderVirtualTextureVolumeId id) const noexcept {
    return IsLive(id) ? &rows_[id.slot.index].desc : nullptr;
}

const RenderVirtualTextureVolumeDesc*
RenderVirtualTextureVolumeTable::FindActive(RenderVirtualTextureId texture) const noexcept {
    const VirtualTextureVolumeChoice* const choice = ChoiceOf(choices_.View(), texture);
    return choice != nullptr ? &rows_[choice->row].desc : nullptr;
}

const RenderVirtualTextureVolumeDesc*
RenderVirtualTextureVolumeTable::FindDrawable(RenderVirtualTextureId texture) const noexcept {
    const VirtualTextureVolumeChoice* const choice = ChoiceOf(choices_.View(), texture);
    return choice != nullptr && !choice->isUnavailable ? &rows_[choice->row].desc : nullptr;
}

void RenderVirtualTextureVolumeTable::SetUnavailable(RenderVirtualTextureId texture,
                                                     bool isUnavailable) noexcept {
    for (VirtualTextureVolumeChoice& choice : choices_) {
        if (choice.texture == texture && choice.isUnavailable != isUnavailable) {
            choice.isUnavailable = isUnavailable;
            ++choiceRevision_;
        }
    }
}

void RenderVirtualTextureVolumeTable::Violation(const char* command,
                                                RenderVirtualTextureVolumeId id,
                                                const char* reason) noexcept {
    ++contractViolations_;
    Log::Error(LogRenderer,
               "Render virtual texture volume {Command} ignored for volume {Index}:{Generation}: "
               "{Reason}",
               command, id.slot.index, id.slot.generation, reason);
}

void RenderVirtualTextureVolumeTable::Apply(const SceneChangeList& changes) noexcept {
    for (const RenderVirtualTextureVolumeId id : changes.virtualTextureVolumeRemoves) {
        if (!IsLive(id)) {
            Violation("remove", id, "the volume id is not live");
            continue;
        }

        rows_[id.slot.index].alive = false;
        --liveCount_;
        changed_ = true;
    }

    for (const RenderVirtualTextureVolumeAdd& add : changes.virtualTextureVolumeAdds) {
        if (add.id.IsNull() || add.id.slot.index >= rows_.Size()) {
            Violation("add", add.id, "the id is null or its index exceeds RenderIdIndexLimit");
            continue;
        }

        Row& row = rows_[add.id.slot.index];
        if (row.alive) {
            Violation("add", add.id, "the volume index is already live");
            continue;
        }

        if (add.id.slot.generation <= row.generation) {
            Violation("add", add.id, "the generation is not newer than the removed volume");
            continue;
        }

        if (const char* const reason = ValidateDesc(add.desc)) {
            Violation("add", add.id, reason);
            continue;
        }

        row = Row{add.desc, add.id.slot.generation, true, false};
        ++liveCount_;
        changed_ = true;
    }

    for (const RenderVirtualTextureVolumeUpdate& update : changes.virtualTextureVolumeUpdates) {
        if (!IsLive(update.id)) {
            Violation("update", update.id, "the volume id is not live");
            continue;
        }

        if (const char* const reason = ValidateDesc(update.desc)) {
            Violation("update", update.id, reason);
            continue;
        }

        RenderVirtualTextureVolumeDesc& desc = rows_[update.id.slot.index].desc;
        if (update.desc.texture != desc.texture || update.desc.order != desc.order) {
            Violation("update", update.id, "the virtual texture and the order cannot change");
            continue;
        }

        desc = update.desc;
        changed_ = true;
    }
}

// 고를 수 있는 볼륨인가다. 크기가 틀렸으면 처음 한 번 알린다.
bool RenderVirtualTextureVolumeTable::IsUsable(uint32 index) noexcept {
    Row& row = rows_[index];
    if (!row.alive) {
        return false;
    }

    if (CoversVolume(row.desc.localToWorld.scale)) {
        row.scaleReported = false;
        return !row.desc.polyteOnly || polyteUsable_;
    }

    if (!row.scaleReported) {
        row.scaleReported = true;
        Log::Warning(LogRenderer,
                     "Virtual texture volume {Index} for {Asset} is not used: its scale must be "
                     "greater than 0 on every axis",
                     index, row.desc.texture.asset);
    }

    return false;
}

void RenderVirtualTextureVolumeTable::AddCandidate(uint32 index) noexcept {
    const RenderVirtualTextureVolumeDesc& desc = rows_[index].desc;
    for (VirtualTextureVolumeChoice& choice : choices_) {
        if (choice.texture == desc.texture) {
            ++choice.candidates;
            choice.row = desc.order > rows_[choice.row].desc.order ? index : choice.row;
            return;
        }
    }

    // 자리는 Reserve가 잡았다.
    const VirtualTextureVolumeChoice* const before =
        ChoiceOf(previousChoices_.View(), desc.texture);
    (void)choices_.TryPushBack(VirtualTextureVolumeChoice{
        desc.texture, index, 1, before != nullptr && before->isUnavailable});
}

void RenderVirtualTextureVolumeTable::ReportSharedTextures() const noexcept {
    for (const VirtualTextureVolumeChoice& choice : choices_) {
        const VirtualTextureVolumeChoice* const before =
            ChoiceOf(previousChoices_.View(), choice.texture);
        if (choice.candidates > 1 && (before == nullptr || before->candidates < 2)) {
            Log::Warning(LogRenderer,
                         "{Count} volumes hold the virtual texture {Asset}; only the one added "
                         "last is used",
                         choice.candidates, choice.texture.asset);
        }
    }
}

void RenderVirtualTextureVolumeTable::Choose(bool polyteUsable) noexcept {
    if (!changed_ && polyteUsable == polyteUsable_) {
        return;
    }

    changed_ = false;
    ++choiceRevision_;
    polyteUsable_ = polyteUsable;
    Array<VirtualTextureVolumeChoice> last = Move(choices_);
    choices_ = Move(previousChoices_);
    previousChoices_ = Move(last);
    choices_.Clear();
    for (uint32 index = 0; index < RowCount(); ++index) {
        if (IsUsable(index)) {
            AddCandidate(index);
        }
    }

    ReportSharedTextures();
}

} // namespace rocks::render
