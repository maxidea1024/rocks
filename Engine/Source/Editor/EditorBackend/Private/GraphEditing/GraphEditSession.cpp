#include <EditorBackend/GraphEditing/GraphEditSession.h>

#include "GraphPatchStep.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>

namespace rocks::editor {

GraphEditSession::GraphEditSession(Allocator& allocator, TransactionHistory& history,
                                   EditorPackageSet& set, AssetId asset, ObjectHandle object,
                                   const GraphBinding& binding, GraphFields fields) noexcept
    : allocator_(allocator), history_(history), set_(set), assetId_(asset), object_(object),
      binding_(binding), fields_(fields), listeners_(allocator) {
}

GraphEditSession::~GraphEditSession() noexcept {
    if (mutator_.Get() != nullptr) {
        mutator_->RemoveListener(*this);
    }
}

Result<void> GraphEditSession::Start() noexcept {
    nodegraph::GraphIdSource& ids = binding_.ids != nullptr ? *binding_.ids : randomIds_;
    auto made = UniquePtr<nodegraph::GraphMutator>::TryMake(
        allocator_, *fields_.document, *fields_.layout, *binding_.registry, ids);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    mutator_ = Move(made.Value());
    auto held = Hold();
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    if (auto initialized = mutator_->Initialize(); !initialized) {
        return initialized;
    }

    domain_ = fields_.document->domain;

    if (auto listened = mutator_->AddListener(*this); !listened) {
        return listened;
    }

    // 옛 버전 노드를 옮긴다(10.1절). UE처럼 열기만으로 dirty로 하지 않는다 — 옮긴 결과는 다음
    // 저장에 함께 쓰이고, 쿠커도 같은 migration을 한다(8.4절).
    nodegraph::GraphMigrationReport report(allocator_);
    if (auto migrated = mutator_->Migrate(detail::GraphBackendSource, report); !migrated) {
        return migrated;
    }

    usize moved = 0;
    usize failed = 0;
    for (const nodegraph::GraphMigrationEntry& entry : report.entries) {
        if (entry.failure == nodegraph::GraphCommandReason::None) {
            ++moved;
        } else {
            ++failed;
        }
    }

    if (moved > 0) {
        Log::Info(LogEditorBackend,
                  "Opening a graph migrated {Count} node(s) to their current versions; the "
                  "change is saved with the next save",
                  moved);
        // 기록 없는 내용 변경이다(문서 revision — 패키지 없음은 집합의 모든 문서가 자기 것으로
        // 본다).
        history_.NoteUnrecorded();
    }

    if (failed > 0) {
        Log::Warning(LogEditorBackend,
                     "Opening a graph could not migrate {Count} node(s); they keep their old "
                     "versions",
                     failed);
    }

    return Result<void>::Success();
}

Result<Borrow<Object>> GraphEditSession::Hold() noexcept {
    auto borrow = history_.Registry().ResolveForWrite<Object>(history_.Access(), object_);
    if (!borrow) {
        return borrow;
    }

    // 객체 저장소는 살아 있는 동안 옮겨지지 않는다(Registry 계약). 다르면 계약 위반이다.
    auto fields = binding_.fields(history_.Registry(), history_.Access(), object_);
    if (!fields) {
        return Result<Borrow<Object>>::Failure(fields.Error());
    }

    if (fields.Value().document != fields_.document || fields.Value().layout != fields_.layout) {
        MarkBroken("its object's graph fields moved", ErrorCode::InvalidArgument);
        return Result<Borrow<Object>>::Failure(ErrorCode::InvalidArgument);
    }

    return borrow;
}

Result<GraphSessionRead> GraphEditSession::Read() noexcept {
    auto borrow = history_.Registry().Resolve<Object>(history_.Access(), object_);
    if (!borrow) {
        return Result<GraphSessionRead>::Failure(borrow.Error());
    }

    auto fields = binding_.fields(history_.Registry(), history_.Access(), object_);
    if (!fields) {
        return Result<GraphSessionRead>::Failure(fields.Error());
    }

    if (fields.Value().document != fields_.document || fields.Value().layout != fields_.layout) {
        MarkBroken("its object's graph fields moved", ErrorCode::InvalidArgument);
        return Result<GraphSessionRead>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<GraphSessionRead>::Success(
        GraphSessionRead(Move(borrow.Value()), fields_, *binding_.registry));
}

void GraphEditSession::MarkBroken(StringView reason, ErrorCode error) noexcept {
    if (!broken_) {
        Log::Error(LogEditorBackend,
                   "A graph edit session stops editing until its package is reopened: {Reason} "
                   "({Error})",
                   reason, ErrorCodeName(error));
    }

    broken_ = true;
    history_.RequestReset();
}

void GraphEditSession::SyncBroken() noexcept {
    if (!broken_ && mutator_.Get() != nullptr && mutator_->IsBroken()) {
        MarkBroken("changed node types could not be applied to its document",
                   ErrorCode::DependencyFailed);
    }
}

void GraphEditSession::RecordOverrides() noexcept {
    const Guid fields[] = {binding_.documentField, binding_.layoutField};
    for (const Guid field : fields) {
        const PathStep path[] = {PathStep{field}};
        if (auto recorded = set_.RecordOverride(object_, path);
            !recorded && recorded.Error() != ErrorCode::NotFound) {
            Log::Warning(LogEditorBackend,
                         "A graph field could not be recorded as an override ({Error}); the "
                         "graph may be dropped on save when it equals the class default",
                         ErrorCodeName(recorded.Error()));
        }
    }
}

Result<void> GraphEditSession::AddListener(GraphEditListener& listener) noexcept {
    return listeners_.TryPushBack(&listener);
}

void GraphEditSession::RemoveListener(GraphEditListener& listener) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index] != &listener) {
            continue;
        }

        if (notifying_ > 0) {
            listeners_[index] = nullptr;
            removedWhileNotifying_ = true;
        } else {
            (void)listeners_.TryRemoveAt(index, 1);
        }

        return;
    }
}

void GraphEditSession::OnGraphChanged(const nodegraph::GraphChangeBatch& batch) noexcept {
    // 발행 중 더한 구독자는 다음 발행부터 받는다.
    const usize count = listeners_.Size();
    ++notifying_;
    for (usize index = 0; index < count; ++index) {
        if (GraphEditListener* listener = listeners_[index]; listener != nullptr) {
            listener->OnGraphEdited(*this, batch);
        }
    }

    --notifying_;
    if (notifying_ == 0 && removedWhileNotifying_) {
        removedWhileNotifying_ = false;
        for (usize index = listeners_.Size(); index > 0; --index) {
            if (listeners_[index - 1] == nullptr) {
                (void)listeners_.TryRemoveAt(index - 1, 1);
            }
        }
    }
}

} // namespace rocks::editor
