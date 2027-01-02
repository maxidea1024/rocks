#include "MeshModelingToolsLog.h"
#include "MeshToolStep.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Text.h>
#include <MeshModelingTools/MeshTool.h>
#include <MeshModelingTools/MeshToolHost.h>
#include <MeshModelingTools/MeshToolListener.h>
#include <MeshModelingTools/MeshToolSession.h>
#include <Object/ObjectRegistry.h>

// 도구를 켜고 끝내는 차례와 기록이다(Docs/Design/MeshModeling 2.2절, 2.4절). 입력은
// MeshToolSessionInput.cpp, 설정은 MeshToolSettings.cpp다.
namespace rocks::editor {

namespace {

constexpr StringView StartToolTitle("Activate Tool");
constexpr StringView ApplyMeshTitle("Apply Mesh Changes");

// 제스처가 막아 둔 구조 기록을 이 범위 동안 연다.
class GestureGap {
public:
    explicit GestureGap(TransactionHistory& history) noexcept
        : history_(history), isHeld_(history.ExclusiveInteractionOpen()) {
        if (isHeld_) {
            history_.EndExclusiveInteraction();
        }
    }
    ~GestureGap() noexcept {
        if (isHeld_) {
            // 방금 내린 것이라 실패하지 않는다.
            (void)history_.BeginExclusiveInteraction();
        }
    }
    GestureGap(const GestureGap&) = delete;
    GestureGap& operator=(const GestureGap&) = delete;

private:
    TransactionHistory& history_;
    const bool isHeld_;
};

} // namespace

MeshToolSession::MeshToolSession(Allocator& allocator, MeshToolRegistry& registry,
                                 MeshToolHost& host) noexcept
    : allocator_(allocator), registry_(registry), host_(host), listeners_(allocator),
      request_(allocator) {
}

MeshToolSession::~MeshToolSession() noexcept {
    if (auto closed = Close(); !closed) {
        // 기록부에 남은 단계가 부서진 세션을 가리키게 된다.
        Log::Fatal(LogMeshModeling,
                   "A mesh tool session ended while its history was busy ({Error})",
                   ErrorCodeName(closed.Error()));
    }
}

Result<void> MeshToolSession::Open() noexcept {
    if (open_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto added = registry_.AddSession(*this); !added) {
        return added;
    }

    EditObservers* observers = host_.History().Registry().GetEditObservers();
    auto observed =
        observers != nullptr ? observers->Add(*this) : Result<void>::Failure(ErrorCode::NotReady);
    if (!observed) {
        registry_.RemoveSession(*this);
        return observed;
    }

    open_ = true;
    return Result<void>::Success();
}

Result<void> MeshToolSession::Close() noexcept {
    if (!open_) {
        return Result<void>::Success();
    }

    if (callDepth_ > 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    request_.kind = RequestKind::None;
    SettleEdits(false);
    if (active_ != nullptr) {
        if (auto idle = host_.History().CheckIdle(); !idle) {
            return idle;
        }

        if (leaving_) {
            TryRelease();
        } else if (auto ended = EndNow(MeshToolEnd::Cancel, false); !ended) {
            return ended;
        }

        if (active_ != nullptr) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        request_.kind = RequestKind::None;
    }

    if (EditObservers* observers = host_.History().Registry().GetEditObservers();
        observers != nullptr) {
        observers->Remove(*this);
    }

    registry_.RemoveSession(*this);
    open_ = false;
    return Result<void>::Success();
}

bool MeshToolSession::CanStart(StringView id) const noexcept {
    const MeshToolRegistry::Entry* entry = registry_.Find(id);
    return open_ && entry != nullptr &&
           (!entry->canStart.IsBound() || entry->canStart.Execute(host_));
}

Result<void> MeshToolSession::Start(StringView id) noexcept {
    if (!open_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (registry_.Find(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    SettleEdits(true);
    if (MustDefer()) {
        return Defer(RequestKind::Start, id, MeshToolEnd::Cancel, false);
    }

    // 미뤄 둔 앞의 요청은 이것으로 바뀐다.
    request_.kind = RequestKind::None;
    auto started = StartNow(id);
    RunRequest();
    return started;
}

Result<void> MeshToolSession::End(MeshToolEnd end, bool applies) noexcept {
    if (active_ == nullptr || leaving_) {
        return Result<void>::Success();
    }

    SettleEdits(end != MeshToolEnd::Cancel);
    if (MustDefer()) {
        return Defer(RequestKind::End, {}, end, applies);
    }

    request_.kind = RequestKind::None;
    auto ended = EndNow(end, applies);
    RunRequest();
    return ended;
}

Result<void> MeshToolSession::EndIfAble(bool applies) noexcept {
    if (active_ == nullptr || leaving_) {
        return Result<void>::Success();
    }

    SettleEdits(true);
    if (MustDefer()) {
        return Defer(RequestKind::EndIfAble, {}, MeshToolEnd::Cancel, applies);
    }

    request_.kind = RequestKind::None;
    auto ended = EndIfAbleNow(applies);
    RunRequest();
    return ended;
}

Result<void> MeshToolSession::AcceptOrComplete() noexcept {
    return End(HasAccept() ? MeshToolEnd::Accept : MeshToolEnd::Complete, appliesOnAccept_);
}

Result<void> MeshToolSession::CancelOrComplete() noexcept {
    return HasAccept() ? End(MeshToolEnd::Cancel) : End(MeshToolEnd::Complete, appliesOnAccept_);
}

const MeshTool* MeshToolSession::Active() const noexcept {
    return active_ != nullptr ? active_->tool.Get() : nullptr;
}

StringView MeshToolSession::ActiveId() const noexcept {
    return active_ != nullptr ? active_->id.View() : StringView{};
}

bool MeshToolSession::AcceptsInput() const noexcept {
    return active_ != nullptr && !starting_ && !finishing_ && !leaving_ && !startUndone_;
}

bool MeshToolSession::HasAccept() const noexcept {
    return active_ != nullptr && active_->tool->HasAccept();
}

bool MeshToolSession::CanAccept() const noexcept {
    return AcceptsInput() && active_->tool->HasAccept() && active_->tool->CanAccept();
}

ObjectHandle MeshToolSession::Settings() const noexcept {
    return active_ != nullptr ? active_->settings.Handle() : ObjectHandle{};
}

Result<void> MeshToolSession::AddListener(MeshToolListener& listener) noexcept {
    for (const MeshToolListener* other : listeners_) {
        if (other == &listener) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return listeners_.TryPushBack(&listener);
}

void MeshToolSession::RemoveListener(MeshToolListener& listener) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index] != &listener) {
            continue;
        }

        // 알림 중이면 자리만 비우고 알림이 끝난 뒤 줄인다.
        if (notifying_ > 0) {
            listeners_[index] = nullptr;
        } else {
            (void)listeners_.TryRemoveAt(index, 1);
        }

        return;
    }
}

template <class Send>
void MeshToolSession::Notify(Send&& send) noexcept {
    {
        Call call(*this);
        ++notifying_;
        // 알림 중에 더한 관찰자는 이번 알림을 받지 않는다.
        const usize count = listeners_.Size();
        for (usize index = 0; index < count; ++index) {
            if (listeners_[index] != nullptr) {
                send(*listeners_[index]);
            }
        }

        --notifying_;
    }

    if (notifying_ == 0) {
        for (usize index = listeners_.Size(); index > 0; --index) {
            if (listeners_[index - 1] == nullptr) {
                (void)listeners_.TryRemoveAt(index - 1, 1);
            }
        }
    }
}

bool MeshToolSession::NeedsTick() const noexcept {
    return leaving_ || startUndone_ || request_.kind != RequestKind::None ||
           (AcceptsInput() && (hasNewBone_ || active_->tool->NeedsTick()));
}

void MeshToolSession::Tick(double seconds) noexcept {
    if (callDepth_ > 0) {
        return;
    }

    if (leaving_) {
        TryRelease();
    } else if (startUndone_ && active_ != nullptr && host_.History().CheckIdle()) {
        (void)EndNow(MeshToolEnd::Cancel, false);
    }

    RunRequest();
    SendCurrentBone();
    if (AcceptsInput() && active_->tool->NeedsTick()) {
        {
            Call call(*this);
            active_->tool->Tick(seconds);
        }

        RunRequest();
    }
}

void MeshToolSession::NoteCurrentBone() noexcept {
    if (active_ == nullptr || leaving_) {
        return;
    }

    hasNewBone_ = true;
    if (callDepth_ == 0) {
        SendCurrentBone();
    }

    host_.RequestUpdate();
}

void MeshToolSession::SendCurrentBone() noexcept {
    if (!hasNewBone_ || !AcceptsInput()) {
        return;
    }

    hasNewBone_ = false;
    Call call(*this);
    active_->tool->OnCurrentBoneChanged();
}

void MeshToolSession::ClearShown() noexcept {
    host_.ShowPreview(nullptr);
    // 지우는 것은 실패하지 않는다.
    (void)host_.ShowVertexColors({});
    host_.ShowNotice(Text{});
    host_.ShowPointerText(Text{}, {});
}

void MeshToolSession::OnBeforeEdit(const EditBatch& batch) noexcept {
    (void)batch;
}

void MeshToolSession::OnAfterEdit(const EditBatch& batch) noexcept {
    NoteSettingsEdit(batch.objects);
}

void MeshToolSession::OnEditCancelled(const EditBatch& batch) noexcept {
    NoteSettingsEdit(batch.objects);
}

void MeshToolSession::OnUndoApplied(const EditBatch& batch) noexcept {
    NoteSettingsEdit(batch.objects);
}

void MeshToolSession::NoteSettingsEdit(Span<const ObjectHandle> objects) noexcept {
    const ObjectHandle settings = Settings();
    if (settings.IsNull() || !AcceptsInput()) {
        return;
    }

    for (const ObjectHandle object : objects) {
        if (object == settings) {
            // 기록부가 알리는 중이므로 도구가 낸 요청은 다음 Tick에 한다.
            if (!editsSetting_) {
                Call call(*this);
                active_->tool->OnSettingsChanged();
            }

            Notify([this](MeshToolListener& listener) noexcept {
                listener.OnToolSettingsChanged(*this);
            });
            host_.RequestUpdate();
            return;
        }
    }
}

bool MeshToolSession::MustDefer() const noexcept {
    return callDepth_ > 0 || !host_.History().CheckIdle();
}

Result<void> MeshToolSession::Defer(RequestKind kind, StringView id, MeshToolEnd end,
                                    bool applies) noexcept {
    if (auto named = request_.id.TryAssign(id); !named) {
        return named;
    }

    request_.kind = kind;
    request_.end = end;
    request_.applies = applies;
    host_.RequestUpdate();
    return Result<void>::Success();
}

void MeshToolSession::RunRequest() noexcept {
    if (request_.kind == RequestKind::None || callDepth_ > 0) {
        return;
    }

    SettleEdits(request_.kind != RequestKind::End || request_.end != MeshToolEnd::Cancel);
    if (MustDefer()) {
        host_.RequestUpdate();
        return;
    }

    // 하는 동안 새 요청이 올 수 있어 먼저 꺼낸다. 새 요청은 다음 Tick에 한다.
    Request request(allocator_);
    request.kind = request_.kind;
    request.id = Move(request_.id);
    request.end = request_.end;
    request.applies = request_.applies;
    request_.kind = RequestKind::None;
    auto done = Result<void>::Success();
    if (request.kind == RequestKind::Start) {
        done = StartNow(request.id.View());
    } else if (active_ != nullptr && !leaving_) {
        done = request.kind == RequestKind::End ? EndNow(request.end, request.applies)
                                                : EndIfAbleNow(request.applies);
    }

    if (!done) {
        Log::Warning(LogMeshModeling, "A mesh tool could not be started or ended: {Error}",
                     ErrorCodeName(done.Error()));
    }

    if (request_.kind != RequestKind::None) {
        host_.RequestUpdate();
    }
}

Result<void> MeshToolSession::StartNow(StringView id) noexcept {
    // id가 끝날 도구의 것일 수 있어 도구를 끝내기 전에 사본을 뜬다.
    auto made = UniquePtr<ActiveTool>::TryMake(allocator_, allocator_, *this);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ActiveTool& next = *made.Value();
    if (auto named = next.id.TryAssign(id); !named) {
        return named;
    }

    const MeshToolRegistry::Entry* entry = registry_.Find(next.id.View());
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!CanStart(next.id.View())) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (active_ != nullptr) {
        if (!leaving_) {
            if (auto ended = EndIfAbleNow(false); !ended) {
                return ended;
            }
        }

        if (active_ != nullptr) {
            return Defer(RequestKind::Start, next.id.View(), MeshToolEnd::Cancel, false);
        }

        // 끝났다는 알림에서 등록이 바뀌었을 수 있다.
        entry = registry_.Find(next.id.View());
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    next.lease = entry->lease;
    next.handle = entry->handle;
    if (auto settings = MakeSettings(*entry, next); !settings) {
        return settings;
    }

    auto tool = entry->make.Execute(allocator_);
    if (!tool) {
        DropSettings(next);
        return Result<void>::Failure(tool.Error());
    }

    next.tool = Move(tool.Value());
    active_ = Move(made.Value());
    starting_ = true;
    hasNewBone_ = false;
    auto started = Result<void>::Success();
    {
        Call call(*this);
        started = active_->tool->Start(active_->context);
    }

    starting_ = false;
    if (!started) {
        ClearShown();
        DropSettings(*active_);
        active_.Reset();
        return started;
    }

    UniquePtr<MeshToolChange> none;
    if (auto recorded = RecordStep(none, StartToolTitle); !recorded) {
        (void)EndNow(MeshToolEnd::Cancel, false);
        return recorded;
    }

    Notify([this](MeshToolListener& listener) noexcept { listener.OnToolStarted(*this); });
    host_.RequestUpdate();
    return Result<void>::Success();
}

Result<void> MeshToolSession::EndIfAbleNow(bool applies) noexcept {
    MeshToolEnd end = MeshToolEnd::Complete;
    if (startUndone_) {
        end = MeshToolEnd::Cancel;
    } else if (active_->tool->HasAccept()) {
        end = active_->tool->CanAccept() ? MeshToolEnd::Accept : MeshToolEnd::Cancel;
    }

    return EndNow(end, applies && end != MeshToolEnd::Cancel);
}

Result<void> MeshToolSession::EndNow(MeshToolEnd end, bool applies) noexcept {
    // 시작을 되돌린 도구는 취소로만 끝난다.
    if (startUndone_) {
        end = MeshToolEnd::Cancel;
    }

    const bool hasAccept = active_->tool->HasAccept();
    if ((end == MeshToolEnd::Accept && !hasAccept) || (end == MeshToolEnd::Complete && hasAccept)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (end == MeshToolEnd::Accept && !active_->tool->CanAccept()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    LosePress();
    leavingBy_ = end;
    if (end != MeshToolEnd::Cancel) {
        if (auto finished = FinishKeeping(end, applies); !finished) {
            return finished;
        }
    } else {
        finishing_ = true;
        auto finished = Result<void>::Success();
        {
            Call call(*this);
            finished = active_->tool->Finish(end);
        }

        finishing_ = false;
        if (!finished) {
            Log::Error(LogMeshModeling, "The mesh tool {Tool} did not cancel cleanly: {Error}",
                       active_->id.View(), ErrorCodeName(finished.Error()));
        }
    }

    leaving_ = true;
    TryRelease();
    return Result<void>::Success();
}

Result<void> MeshToolSession::FinishKeeping(MeshToolEnd end, bool applies) noexcept {
    finishing_ = true;
    auto finished = Result<void>::Success();
    {
        Call call(*this);
        finished = active_->tool->Finish(end);
    }

    finishing_ = false;
    TransactionHistory& history = host_.History();
    if (!finished) {
        if (accepting_.IsOpen()) {
            if (auto undone = accepting_.Cancel(); !undone) {
                Log::Error(LogMeshModeling,
                           "The mesh of the tool {Tool} could not be taken back: {Error}",
                           active_->id.View(), ErrorCodeName(undone.Error()));
                accepting_ = TransactionToken{};
            }
        }

        return finished;
    }

    if (applies && !accepting_.IsOpen()) {
        auto begun = history.BeginToken(ApplyMeshTitle);
        if (begun) {
            accepting_ = Move(begun.Value());
        } else {
            Log::Error(LogMeshModeling, "The edited mesh could not be applied: {Error}",
                       ErrorCodeName(begun.Error()));
        }
    }

    if (applies && accepting_.IsOpen()) {
        // 까닭은 host가 남겼다. 결과는 편집 중인 메시에 있으므로 도구는 끝낸다.
        Call call(*this);
        (void)host_.ApplyToAsset();
    }

    if (accepting_.IsOpen()) {
        if (auto closed = accepting_.End(); !closed) {
            Log::Error(LogMeshModeling, "The edit of the tool {Tool} could not be closed: {Error}",
                       active_->id.View(), ErrorCodeName(closed.Error()));
        }
    }

    return Result<void>::Success();
}

void MeshToolSession::TryRelease() noexcept {
    const ObjectHandle settings = Settings();
    const auto objects =
        settings.IsNull() ? Span<const ObjectHandle>{} : Span<const ObjectHandle>(&settings, 1);
    const MeshToolSession* owner = this;
    if (auto detached = host_.History().DetachSteps(owner, objects); !detached) {
        // 남은 단계가 도구를 가리키므로 도구를 두고 다음 Tick에 다시 한다.
        host_.RequestUpdate();
        return;
    }

    KeepSettings();
    UniquePtr<ActiveTool> ended = Move(active_);
    leaving_ = false;
    startUndone_ = false;
    pressed_ = false;
    if (request_.kind == RequestKind::End || request_.kind == RequestKind::EndIfAble) {
        request_.kind = RequestKind::None;
    }

    // 미리보기는 도구의 메시다.
    ClearShown();
    {
        Call call(*this);
        ended->tool.Reset();
    }

    DropSettings(*ended);
    Notify([this, &ended](MeshToolListener& listener) noexcept {
        listener.OnToolEnded(*this, ended->id.View(), leavingBy_);
    });
    host_.RequestUpdate();
}

void MeshToolSession::OnToolUnregistered(uint64 handle) noexcept {
    if (active_ == nullptr || active_->handle != handle) {
        return;
    }

    if (callDepth_ > 0) {
        Log::Fatal(LogMeshModeling, "The mesh tool {Tool} was unregistered from its own call",
                   active_->id.View());
    }

    if (leaving_) {
        return;
    }

    // 기록부가 바쁘면 쉬게 된 뒤 끝낸다. 그때까지 도구가 코드 lease를 쥔다.
    if (auto ended = End(MeshToolEnd::Cancel); !ended) {
        Log::Error(LogMeshModeling, "The unregistered mesh tool {Tool} did not end: {Error}",
                   ActiveId(), ErrorCodeName(ended.Error()));
    }
}

void MeshToolSession::OnToolListChanged() noexcept {
    Notify([this](MeshToolListener& listener) noexcept { listener.OnToolListChanged(*this); });
}

Result<void> MeshToolSession::RecordStep(UniquePtr<MeshToolChange>& change,
                                         StringView title) noexcept {
    if (!AcceptsInput()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    TransactionHistory& history = host_.History();
    auto made = UniquePtr<detail::MeshToolStep>::TryMake(allocator_, *this, Move(change));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    detail::MeshToolStep& step = *made.Value();
    UniquePtr<StructuralStep> owned = Move(made.Value());
    if (gesture_.IsOpen()) {
        const GestureGap gap(history);
        auto recorded = history.RecordStructural(owned);
        if (!recorded) {
            change = step.TakeChange();
        }

        return recorded;
    }

    auto token = history.BeginToken(title);
    if (!token) {
        change = step.TakeChange();
        return Result<void>::Failure(token.Error());
    }

    if (auto recorded = history.RecordStructural(owned); !recorded) {
        change = step.TakeChange();
        (void)token.Value().Cancel();
        return recorded;
    }

    return token.Value().End();
}

Result<void> MeshToolSession::CommitMesh(DynamicMesh&& mesh, StringView title) noexcept {
    if (active_ == nullptr || starting_ || leaving_ || startUndone_ ||
        (finishing_ && leavingBy_ == MeshToolEnd::Cancel)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    TransactionHistory& history = host_.History();
    if (finishing_) {
        if (!accepting_.IsOpen()) {
            auto begun = history.BeginToken(title);
            if (!begun) {
                return Result<void>::Failure(begun.Error());
            }

            accepting_ = Move(begun.Value());
        }

        return host_.Commit(Move(mesh));
    }

    if (gesture_.IsOpen()) {
        const GestureGap gap(history);
        return host_.Commit(Move(mesh));
    }

    auto token = history.BeginToken(title);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    if (auto committed = host_.Commit(Move(mesh)); !committed) {
        (void)token.Value().Cancel();
        return committed;
    }

    return token.Value().End();
}

Result<void> MeshToolSession::BeginGesture(StringView title) noexcept {
    if (!AcceptsInput()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    TransactionHistory& history = host_.History();
    if (gesture_.IsOpen() || !history.CheckIdle()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto token = history.BeginToken(title);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    if (auto exclusive = history.BeginExclusiveInteraction(); !exclusive) {
        (void)token.Value().End();
        return exclusive;
    }

    gesture_ = Move(token.Value());
    return Result<void>::Success();
}

void MeshToolSession::EndGesture() noexcept {
    if (!gesture_.IsOpen()) {
        return;
    }

    host_.History().EndExclusiveInteraction();
    if (auto closed = gesture_.End(); !closed) {
        Log::Error(LogMeshModeling, "The edit of a mesh tool could not be closed: {Error}",
                   ErrorCodeName(closed.Error()));
    }

    host_.RequestUpdate();
}

void MeshToolSession::SetStartUndone(bool undone) noexcept {
    // 수락이나 취소가 이미 끝난 도구는 그대로 끝난다.
    startUndone_ = undone && active_ != nullptr && !leaving_;
    host_.RequestUpdate();
}

} // namespace rocks::editor
