#include <EditorBackend/Documents/EditDocument.h>

#include <EditorBackend/EditorBackendLog.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <Platform/Fatal.h>

namespace rocks::editor {

EditDocument::EditDocument(Allocator& allocator, RegistryEditing& editing) noexcept
    : editing_(editing), selection_(allocator, *this), listeners_(allocator) {
}

EditDocument::~EditDocument() {
    // 표에 해제된 포인터가 남으면 Find가 위험하다 — 계약 위반이다.
    if (id_.IsValid()) {
        platform::Fatal("An edit document is destroyed while still registered; unregister it "
                        "first");
    }

    if (openDrags_ != 0) {
        platform::Fatal("An edit document is destroyed while an interactive edit command on it "
                        "is unfinished; commit or cancel it first");
    }

    Stop();
}

Result<void> EditDocument::Start() noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added = editing_.Observers().Add(*this); !added) {
        return added;
    }

    if (auto listened = editing_.History().AddListener(*this); !listened) {
        editing_.Observers().Remove(*this);
        return listened;
    }

    started_ = true;
    return Result<void>::Success();
}

void EditDocument::AdjustOpenDrags(int32 delta) noexcept {
    const int64 next = static_cast<int64>(openDrags_) + delta;
    if (next < 0 || next > static_cast<int64>(NumericLimits<uint32>::Max())) {
        platform::Fatal("An edit document's unfinished interactive edit count went out of range; "
                        "drag begin and end calls are unbalanced");
    }

    openDrags_ = static_cast<uint32>(next);
}

void EditDocument::Stop() noexcept {
    if (!started_) {
        return;
    }

    editing_.History().RemoveListener(*this);
    editing_.Observers().Remove(*this);
    started_ = false;
}

Result<void> EditDocument::AddListener(DocumentListener& listener) noexcept {
    for (const DocumentListener* each : listeners_) {
        if (each == &listener) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return listeners_.TryPushBack(&listener);
}

void EditDocument::RemoveListener(DocumentListener& listener) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index] != &listener) {
            continue;
        }

        // 발행 중이면 자리를 비워 두고 발행이 끝난 뒤 지운다(뒤 구독자의 색인이 밀리지 않게).
        if (emitting_ > 0) {
            listeners_[index] = nullptr;
            listenerRemoved_ = true;
        } else {
            (void)listeners_.TryRemoveAt(index, 1);
        }

        return;
    }
}

void EditDocument::OnBeforeEdit(const EditBatch& batch) noexcept {
    (void)batch;
}

Result<EditOutcome> EditDocument::RevertToDefault(Span<const ObjectHandle> targets,
                                                  PropertyPath path, Allocator& scratch,
                                                  EditOrigin origin) noexcept {
    TransactionHistory& history = History();
    return EditRevertToNodeBaseline(history.Registry(), history.Access(), targets, path, scratch,
                                    origin);
}

void EditDocument::OnAfterEdit(const EditBatch& batch) noexcept {
    if (const CommandIssue refused = TakeResultIssue();
        refused != CommandIssue::None && batch.kind != EditChangeKind::Interactive) {
        NotifyEditRefused(refused);
    }

    for (const EditObjectResult& result : batch.results) {
        if (result.changed && Contains(result.object)) {
            Bump();
            return;
        }
    }
}

void EditDocument::OnEditCancelled(const EditBatch& batch) noexcept {
    // 끌기 취소는 시작 값을 되쓴다. BeforeEdit 실패의 취소는 쓰지 않았지만 둘을 가르지 않는다(한
    // 번 더 오를 뿐이다).
    for (const ObjectHandle object : batch.objects) {
        if (Contains(object)) {
            Bump();
            return;
        }
    }
}

void EditDocument::OnUndoApplied(const EditBatch& batch) noexcept {
    for (const EditObjectResult& result : batch.results) {
        if (result.write != EditWriteState::NotWritten && Contains(result.object)) {
            // 객체 교체 구간 안(Sparks reload의 참조 교체 등)이면 구독자가 아직 잇지 않은 handle을
            // 보지 않게 구간을 닫는 통지까지 미룬다(15장 15.13절 2).
            if (editing_.History().IsReplacingObjects()) {
                deferredBump_ = true;
                return;
            }

            Bump();
            return;
        }
    }
}

void EditDocument::OnTransactionEvent(const TransactionEvent& event) noexcept {
    // 기록부를 나눠 쓰는 문서는 자기 패키지의 변경만 센다(19.3절 — 빈 목록은 모름이라 센다).
    bool bump = event.contentChanged && ConcernsPackages(event.packages);
    // 교체 구간에서 미룬 revision 올리기는 구간이 닫힌 뒤의 첫 통지에서 한 번 한다.
    if (deferredBump_ && !editing_.History().IsReplacingObjects()) {
        deferredBump_ = false;
        bump = true;
    }

    if (bump) {
        Bump();
    }

    // 기록 없이 사라진 객체를 선택에서 뺀다(18.4절 Prune — 적용이 없앤 객체, 진입점이 바로 지운
    // 객체(기록 시점·기록 없는 구조 변경)).
    if (!event.removed.IsEmpty() || event.contentChanged) {
        (void)selection_.Prune();
    }
}

void EditDocument::Bump() noexcept {
    ++revision_;
    Publish([this](DocumentListener& listener) noexcept {
        listener.OnRevisionChanged(*this, revision_);
    });
}

void EditDocument::NotifyVisibilityChanged() noexcept {
    Publish([this](DocumentListener& listener) noexcept { listener.OnVisibilityChanged(*this); });
}

void EditDocument::NotifyEditRefused(CommandIssue issue) noexcept {
    Publish([this, issue](DocumentListener& listener) noexcept {
        listener.OnEditRefused(*this, issue);
    });
}

void EditDocument::NotifyCurrentFolderChanged() noexcept {
    Publish(
        [this](DocumentListener& listener) noexcept { listener.OnCurrentFolderChanged(*this); });
}

void EditDocument::NotifyActorListChanged() noexcept {
    Publish([this](DocumentListener& listener) noexcept { listener.OnActorListChanged(*this); });
}

template <typename Notify>
void EditDocument::Publish(Notify&& notify) noexcept {
    // 발행 중 추가된 구독자는 이번 발행을 받지 않는다.
    const usize count = listeners_.Size();
    ++emitting_;
    for (usize index = 0; index < count; ++index) {
        if (DocumentListener* listener = listeners_[index]) {
            notify(*listener);
        }
    }

    if (--emitting_ == 0 && listenerRemoved_) {
        listenerRemoved_ = false;
        for (usize index = listeners_.Size(); index > 0; --index) {
            if (listeners_[index - 1] == nullptr) {
                (void)listeners_.TryRemoveAt(index - 1, 1);
            }
        }
    }
}

} // namespace rocks::editor
