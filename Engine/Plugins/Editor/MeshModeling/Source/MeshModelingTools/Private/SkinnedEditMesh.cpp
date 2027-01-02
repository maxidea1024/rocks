#include "MeshModelingToolsLog.h"
#include "SkinnedEditMeshStep.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionToken.h>
#include <MeshModelingTools/SkinnedEditMesh.h>

namespace rocks::editor {

namespace {

// 이 사본의 allocator로 된 메시를 준다. 다른 allocator의 것이면 복사한다.
Result<void> Take(DynamicMesh&& from, DynamicMesh& to) noexcept {
    if (&from.GetAllocator() != &to.GetAllocator()) {
        return to.CopyFrom(from);
    }

    to = Move(from);
    return Result<void>::Success();
}

} // namespace

SkinnedEditMesh::SkinnedEditMesh(Allocator& allocator, TransactionHistory& history) noexcept
    : allocator_(allocator), history_(history), mesh_(allocator), base_(allocator) {
}

SkinnedEditMesh::~SkinnedEditMesh() noexcept {
    if (auto detached = Detach(); !detached) {
        // 기록부에 남은 단계가 부서진 메시를 가리키게 된다.
        Log::Fatal(LogMeshModeling, "An edited mesh ended while its history was busy ({Error})",
                   ErrorCodeName(detached.Error()));
    }
}

Result<void> SkinnedEditMesh::Load(DynamicMesh&& mesh, const ContentHash& source) noexcept {
    DynamicMesh base(allocator_);
    if (auto copied = base.CopyFrom(mesh); !copied) {
        return copied;
    }

    DynamicMesh loaded(allocator_);
    if (auto taken = Take(Move(mesh), loaded); !taken) {
        return taken;
    }

    if (auto detached = Detach(); !detached) {
        return detached;
    }

    mesh_ = Move(loaded);
    base_ = Move(base);
    source_ = source;
    unapplied_ = 0;
    NoteChanged();
    return Result<void>::Success();
}

Result<void> SkinnedEditMesh::Detach() noexcept {
    const SkinnedEditMesh* owner = this;
    return history_.DetachSteps(owner);
}

Result<void> SkinnedEditMesh::Commit(DynamicMesh&& edited) noexcept {
    DynamicMesh next(allocator_);
    if (auto taken = Take(Move(edited), next); !taken) {
        return taken;
    }

    auto recorded = Record(next, base_, unapplied_ + 1, source_);
    if (!recorded) {
        return Result<void>::Failure(recorded.Error());
    }

    if (!recorded.Value()) {
        return Result<void>::Success();
    }

    mesh_ = Move(next);
    ++unapplied_;
    NoteChanged();
    return Result<void>::Success();
}

Result<void> SkinnedEditMesh::NoteApplied(const ContentHash& source) noexcept {
    DynamicMesh next(allocator_);
    if (auto copied = next.CopyFrom(mesh_); !copied) {
        return copied;
    }

    auto recorded = Record(mesh_, next, 0, source);
    if (!recorded) {
        return Result<void>::Failure(recorded.Error());
    }

    if (!recorded.Value()) {
        return Result<void>::Success();
    }

    base_ = Move(next);
    source_ = source;
    unapplied_ = 0;
    NoteChanged();
    return Result<void>::Success();
}

Result<void> SkinnedEditMesh::Discard(StringView title) noexcept {
    if (unapplied_ == 0) {
        return Result<void>::Success();
    }

    DynamicMesh next(allocator_);
    if (auto copied = next.CopyFrom(base_); !copied) {
        return copied;
    }

    auto token = history_.BeginToken(title);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    if (auto recorded = Record(next, base_, 0, source_); !recorded) {
        (void)token.Value().Cancel();
        return Result<void>::Failure(recorded.Error());
    }

    mesh_ = Move(next);
    unapplied_ = 0;
    NoteChanged();
    return token.Value().End();
}

void SkinnedEditMesh::SetOnChanged(Delegate<void()>&& changed) noexcept {
    changed_ = Move(changed);
}

Result<bool> SkinnedEditMesh::Record(const DynamicMesh& nextMesh, const DynamicMesh& nextBase,
                                     uint32 nextUnapplied, const ContentHash& nextSource) noexcept {
    auto made = UniquePtr<detail::SkinnedEditMeshStep>::TryMake(allocator_, *this, allocator_,
                                                                unapplied_, nextUnapplied);
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    if (auto captured = made.Value()->Capture(mesh_, nextMesh, base_, nextBase); !captured) {
        return Result<bool>::Failure(captured.Error());
    }

    if (nextSource != source_) {
        made.Value()->CaptureSource(source_, nextSource);
    }

    // 메시가 그대로인데 남은 변경이 늘 수는 없다. 줄기만 하는 단계는 적용했다는 표시라 기록한다.
    if (made.Value()->KeepsMeshes() && nextUnapplied >= unapplied_) {
        return Result<bool>::Success(false);
    }

    UniquePtr<StructuralStep> step = Move(made.Value());
    if (auto recorded = history_.RecordStructural(step); !recorded) {
        return Result<bool>::Failure(recorded.Error());
    }

    return Result<bool>::Success(true);
}

void SkinnedEditMesh::NoteChanged() noexcept {
    ++revision_;
    (void)changed_.ExecuteIfBound();
}

} // namespace rocks::editor
