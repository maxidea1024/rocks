#include "ClothingState.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Documents/EditDocument.h>

namespace rocks::editor {

ClothingState::ClothingState(Allocator& allocator) noexcept
    : allocator_(allocator), editing_(allocator), snapshot_(allocator) {
}

ClothingState::~ClothingState() noexcept {
    Release();
}

Result<void> ClothingState::Start(const StartArgs& args) noexcept {
    if (args.document == nullptr || args.commands == nullptr || args.mesh.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (document_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    editing_.Set(*args.document, *args.commands, args.mesh, args.window);
    ClothSnapshot next(allocator_);
    auto started = editing_.Read(next);
    if (started) {
        started = args.document->AddListener(*this);
    }

    if (!started) {
        editing_.Reset();
        return started;
    }

    document_ = args.document;
    snapshot_ = Move(next);
    return Result<void>::Success();
}

void ClothingState::Release() noexcept {
    if (document_ == nullptr) {
        return;
    }

    document_->RemoveListener(*this);
    document_ = nullptr;
    editing_.Reset();
    snapshot_.cloths.Clear();
    cloth_ = None;
    lod_ = None;
    mask_ = None;
}

const ClothSnapshot::Cloth* ClothingState::SelectedCloth() const noexcept {
    return cloth_ < snapshot_.cloths.Size() ? &snapshot_.cloths[cloth_] : nullptr;
}

const ClothSnapshot::Lod* ClothingState::SelectedLod() const noexcept {
    const ClothSnapshot::Cloth* cloth = SelectedCloth();
    return cloth != nullptr && lod_ < cloth->lods.Size() ? &cloth->lods[lod_] : nullptr;
}

const ClothSnapshot::Mask* ClothingState::SelectedMask() const noexcept {
    const ClothSnapshot::Lod* lod = SelectedLod();
    return lod != nullptr && mask_ < lod->masks.Size() ? &lod->masks[mask_] : nullptr;
}

void ClothingState::SelectCloth(uint32 cloth) noexcept {
    const uint32 next = cloth < snapshot_.cloths.Size() ? cloth : None;
    if (next == cloth_) {
        return;
    }

    cloth_ = next;
    lod_ = next == None ? None : 0;
    mask_ = next == None ? None : 0;
    ClampSelection();
    changed_.ExecuteIfBound();
}

void ClothingState::SelectLod(uint32 lod) noexcept {
    const ClothSnapshot::Cloth* cloth = SelectedCloth();
    if (cloth == nullptr || lod >= cloth->lods.Size() || lod == lod_) {
        return;
    }

    lod_ = lod;
    mask_ = 0;
    ClampSelection();
    changed_.ExecuteIfBound();
}

void ClothingState::SelectMask(uint32 mask) noexcept {
    const ClothSnapshot::Lod* lod = SelectedLod();
    const uint32 next = lod != nullptr && mask < lod->masks.Size() ? mask : None;
    if (next == mask_) {
        return;
    }

    mask_ = next;
    changed_.ExecuteIfBound();
}

void ClothingState::ClampSelection() noexcept {
    const ClothSnapshot::Cloth* cloth = SelectedCloth();
    if (cloth == nullptr || cloth->lods.IsEmpty()) {
        lod_ = None;
        mask_ = None;
        return;
    }

    if (lod_ >= cloth->lods.Size()) {
        lod_ = static_cast<uint32>(cloth->lods.Size() - 1);
    }

    // 고른 마스크가 없던 LOD는 그대로 비워 둔다.
    const usize masks = cloth->lods[lod_].masks.Size();
    if (masks == 0) {
        mask_ = None;
    } else if (mask_ != None && mask_ >= masks) {
        mask_ = static_cast<uint32>(masks - 1);
    }
}

void ClothingState::OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept {
    (void)document;
    (void)revision;
    ClothSnapshot next(allocator_);
    if (auto read = editing_.Read(next); !read) {
        // 옛 번호로 다른 천을 고치지 않게 비운다.
        Log::Warning(LogEditorMesh, "The clothing data could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        next.cloths.Clear();
    }

    if (const ClothSnapshot::Cloth* selected = SelectedCloth(); selected != nullptr) {
        uint32 found = next.cloths.Size() == snapshot_.cloths.Size() ? cloth_ : None;
        for (uint32 index = 0; index < next.cloths.Size(); ++index) {
            if (next.cloths[index].name == selected->name) {
                found = index;
                break;
            }
        }

        cloth_ = found;
    }

    snapshot_ = Move(next);
    ++generation_;
    ClampSelection();
    changed_.ExecuteIfBound();
}

Result<void> ClothingState::NameText(Name name, String& out) const noexcept {
    if (name.IsNone()) {
        return out.TryAssign("None");
    }

    NamePool* names = editing_.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto lease = names->Acquire(name);
    return lease ? out.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
}

} // namespace rocks::editor
