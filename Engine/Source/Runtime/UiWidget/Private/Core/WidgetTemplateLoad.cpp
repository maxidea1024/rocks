#include <Core/Move.h>
#include <Task/TaskLane.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTemplateLoad.h>
#include <UiWidget/Text/RichTextStyleSheet.generated.h>

namespace rocks::ui {

WidgetTemplateLoad::WidgetTemplateLoad(WidgetTemplateLibrary& library,
                                       AssetManager& manager) noexcept
    : library_(library), manager_(manager), wanted_(library.allocator_),
      requests_(library.allocator_), prepared_(library.allocator_) {
}

WidgetTemplateLoad::~WidgetTemplateLoad() {
    Cancel();
}

Result<void> WidgetTemplateLoad::Start(AssetId asset, LoadPriority priority) noexcept {
    if (asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsActive()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    root_ = asset;
    priority_ = priority;
    invalidations_ = library_.invalidations_;
    if (auto requested = RequestMissing(); !requested) {
        Cancel();
        return Result<void>::Failure(requested.Error());
    }

    return Result<void>::Success();
}

Optional<Result<SharedPtr<const WidgetTemplate>>>
WidgetTemplateLoad::Poll(WidgetCompileDiagnostic* diagnostic) noexcept {
    using Made = Result<SharedPtr<const WidgetTemplate>>;
    if (!IsActive()) {
        return {};
    }

    // 놓은 티켓은 다음 Pump가 처리한다. 여기서 바로 다시 요청하면 로더가 아직 쥔 앞 내용에
    // 합쳐지므로 버리기만 하고 다음 Poll에서 요청한다.
    if (invalidations_ != library_.invalidations_) {
        invalidations_ = library_.invalidations_;
        Discard();
        return {};
    }

    auto complete = TakeArrived();
    if (complete) {
        if (!complete.Value() && !requests_.IsEmpty()) {
            return {};
        }

        complete = RequestMissing();
    }

    if (complete && !complete.Value()) {
        return {};
    }

    Made made = complete ? library_.Link(root_, prepared_.View(), diagnostic)
                         : Made::Failure(complete.Error());
    Cancel();
    return Optional<Made>(Move(made));
}

bool WidgetTemplateLoad::IsActive() const noexcept {
    return !root_.IsNull();
}

void WidgetTemplateLoad::Cancel() noexcept {
    Discard();
    root_ = AssetId{};
}

void WidgetTemplateLoad::Discard() noexcept {
    for (const Request& request : requests_) {
        request.inbox->closed = true;
    }

    requests_.Clear();
    prepared_.Clear();
    wanted_.Clear();
}

Result<bool> WidgetTemplateLoad::RequestMissing() noexcept {
    wanted_.Clear();
    if (auto added = Want(Wanted{root_, false}); !added) {
        return Result<bool>::Failure(added.Error());
    }

    // 걷는 동안 wanted_가 늘어난다. 이미 넣은 에셋은 다시 넣지 않으므로 순환해도 끝난다.
    for (usize index = 0; index < wanted_.Size(); ++index) {
        const Wanted wanted = wanted_[index];
        if (IsCached(wanted) || IsRequested(wanted)) {
            continue;
        }

        if (FindPrepared(wanted) == nullptr) {
            if (auto requested = RequestAsset(wanted); !requested) {
                return Result<bool>::Failure(requested.Error());
            }

            continue;
        }

        const PreparedAsset& prepared = *FindPrepared(wanted);
        if (wanted.styleSheet || !prepared.compiled) {
            continue;
        }

        for (const auto& entry : prepared.compiled.Value().entryAssets_) {
            if (auto added = Want(Wanted{entry.asset, false}); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }

        for (const auto& sheet : prepared.compiled.Value().styleSheets_) {
            if (auto added = Want(Wanted{sheet.asset, true}); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    return Result<bool>::Success(requests_.IsEmpty());
}

Result<bool> WidgetTemplateLoad::TakeArrived() noexcept {
    bool taken = false;
    for (usize index = 0; index < requests_.Size();) {
        Request& request = requests_[index];
        if (!request.inbox->arrived) {
            ++index;
            continue;
        }

        auto added = prepared_.TryEmplaceBack(library_.allocator_);
        if (!added) {
            return Result<bool>::Failure(added.Error());
        }

        PreparedAsset& prepared = *added.Value();
        prepared.asset = request.wanted.asset;
        prepared.styleSheet = request.wanted.styleSheet;
        const Result<AssetLease>& lease = request.inbox->lease;
        auto opened =
            lease ? manager_.With(lease.Value(),
                                  [&](ObjectHandle object) noexcept {
                                      if (prepared.styleSheet) {
                                          prepared.sheet = library_.ReadStyleSheetObject(
                                              manager_.Registry(), object);
                                      } else {
                                          prepared.compiled = library_.CompileObject(
                                              manager_.Registry(), object, &prepared.diagnostic);
                                      }
                                  })
                  : Result<void>::Failure(lease.Error());
        if (!opened) {
            prepared.compiled = Result<WidgetTemplate>::Failure(opened.Error());
            prepared.sheet =
                Result<SharedPtr<const RichTextStyleSheetData>>::Failure(opened.Error());
        }

        // template과 시트 자료는 byte를 복사해 쥐므로 티켓과 lease를 바로 놓는다.
        if (auto removed = requests_.TryRemoveAt(index); !removed) {
            return Result<bool>::Failure(removed.Error());
        }

        taken = true;
    }

    return Result<bool>::Success(taken);
}

Result<void> WidgetTemplateLoad::RequestAsset(const Wanted& wanted) noexcept {
    AssetRequest description;
    description.id = wanted.asset;
    description.expectedType = wanted.styleSheet ? GeneratedType<RichTextStyleSheet>::Id()
                                                 : GeneratedType<WidgetAsset>::Id();
    description.priority = priority_;
    auto inbox = SharedPtr<Inbox>::TryMake(library_.allocator_);
    if (!inbox) {
        return Result<void>::Failure(inbox.Error());
    }

    auto ticket = manager_.RequestAsset(description);
    Result<void> waiting = ticket ? Result<void>::Success() : Result<void>::Failure(ticket.Error());
    if (waiting) {
        auto callback = AssetReadyCallback::TryCreate(
            library_.allocator_,
            [target = inbox.Value()](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
                if (!target->closed) {
                    target->lease = Move(lease);
                    target->arrived = true;
                }
            });
        waiting = callback
                      ? manager_.OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()))
                      : Result<void>::Failure(callback.Error());
    }

    // 요청하지 못한 까닭도 로드 실패처럼 다음 Poll에서 읽는다(잇는 차례에 알리도록).
    if (!waiting) {
        inbox.Value()->lease = Result<AssetLease>::Failure(waiting.Error());
        inbox.Value()->arrived = true;
    }

    Request request;
    request.wanted = wanted;
    request.inbox = inbox.Value();
    if (waiting) {
        request.ticket = Move(ticket.Value());
    }

    auto added = requests_.TryPushBack(Move(request));
    if (!added) {
        inbox.Value()->closed = true;
    }

    return added;
}

Result<void> WidgetTemplateLoad::Want(const Wanted& wanted) noexcept {
    for (const Wanted& known : wanted_) {
        if (known == wanted) {
            return Result<void>::Success();
        }
    }

    return wanted_.TryPushBack(wanted);
}

WidgetTemplateLoad::PreparedAsset* WidgetTemplateLoad::FindPrepared(const Wanted& wanted) noexcept {
    for (PreparedAsset& prepared : prepared_) {
        if (prepared.asset == wanted.asset && prepared.styleSheet == wanted.styleSheet) {
            return &prepared;
        }
    }

    return nullptr;
}

bool WidgetTemplateLoad::IsRequested(const Wanted& wanted) const noexcept {
    for (const Request& request : requests_) {
        if (request.wanted == wanted) {
            return true;
        }
    }

    return false;
}

bool WidgetTemplateLoad::IsCached(const Wanted& wanted) const noexcept {
    return wanted.styleSheet ? library_.sheets_.Find(wanted.asset) != nullptr
                             : library_.cache_.Find(wanted.asset) != nullptr;
}

} // namespace rocks::ui
