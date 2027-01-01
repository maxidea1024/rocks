#include "../EditorViewportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Localization/Loc.h>

// 편집 모드 목록과 전환이다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.4절).
namespace rocks::editor {

namespace {

constexpr TextLiteral SelectionModeName = Loc("EditorViewport.Mode.Selection", "Selection");

} // namespace

EditorModeManager::EditorModeManager(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), selectionName_(SelectionModeName),
      listeners_(allocator) {
}

EditorModeManager::~EditorModeManager() noexcept {
    // 남은 토큰이 나중에 놓이면 부서진 관리자에 닿는다 — 모듈 계약 위반이다.
    if (!entries_.IsEmpty()) {
        Log::Fatal(LogEditorViewport,
                   "{Count} editor modes were still registered when their manager ended; a module "
                   "did not release its token",
                   entries_.Size());
    }
}

Result<EditorModeToken> EditorModeManager::Register(EditorModeDesc&& desc) noexcept {
    if (desc.id.IsEmpty() || desc.displayName.IsEmpty() || desc.command == Guid{} ||
        !desc.make.IsBound()) {
        return Result<EditorModeToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (switching_ || notifying_ != 0) {
        return Result<EditorModeToken>::Failure(ErrorCode::Busy);
    }

    if (desc.id == SelectionModeId || desc.command == SelectionModeCommand) {
        return Result<EditorModeToken>::Failure(ErrorCode::AlreadyExists);
    }

    usize at = entries_.Size();
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& other = *entries_[index];
        if (other.id.View() == desc.id || other.command == desc.command) {
            return Result<EditorModeToken>::Failure(ErrorCode::AlreadyExists);
        }

        // 같은 순서면 먼저 등록한 것 뒤다.
        if (at == entries_.Size() && desc.order < other.order) {
            at = index;
        }
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<EditorModeToken>::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    if (auto named = entry.id.TryAssign(desc.id); !named) {
        return Result<EditorModeToken>::Failure(named.Error());
    }

    entry.lease = Move(desc.lease);
    entry.handle = nextHandle_;
    entry.displayName = Move(desc.displayName);
    entry.icon = desc.icon;
    entry.command = desc.command;
    entry.order = desc.order;
    entry.make = Move(desc.make);
    if (auto inserted = entries_.TryInsert(Move(made.Value()), at); !inserted) {
        return Result<EditorModeToken>::Failure(inserted.Error());
    }

    const uint64 handle = nextHandle_++;
    Notify([this](EditorModeListener& listener) noexcept { listener.OnModesChanged(*this); });
    return Result<EditorModeToken>::Success(EditorModeToken(*this, handle));
}

EditorModeItem EditorModeManager::At(usize index) const noexcept {
    if (index == 0) {
        return {.id = SelectionModeId,
                .displayName = &selectionName_,
                .icon = SelectionModeIcon,
                .command = SelectionModeCommand,
                .active = active_ == nullptr};
    }

    if (index > entries_.Size()) {
        return {};
    }

    const Entry& entry = *entries_[index - 1];
    return {.id = entry.id.View(),
            .displayName = &entry.displayName,
            .icon = entry.icon,
            .command = entry.command,
            .active = active_ == &entry};
}

Result<void> EditorModeManager::Activate(StringView id) noexcept {
    if (switching_ || notifying_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Entry* next = nullptr;
    if (id != SelectionModeId) {
        for (const UniquePtr<Entry>& entry : entries_) {
            if (entry->id.View() == id) {
                next = entry.Get();
                break;
            }
        }

        if (next == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    if (calls_ != 0) {
        pending_ = true;
        pendingHandle_ = next != nullptr ? next->handle : 0;
        return Result<void>::Success();
    }

    return Switch(next);
}

void EditorModeManager::LeaveForWorldEnd() noexcept {
    if (calls_ != 0 || switching_ || notifying_ != 0) {
        Log::Fatal(LogEditorViewport,
                   "The level was closed from inside a call of the editor mode '{Mode}'",
                   ActiveId());
    }

    pending_ = false;
    (void)Switch(nullptr);
}

StringView EditorModeManager::ActiveId() const noexcept {
    return active_ != nullptr ? active_->id.View() : SelectionModeId;
}

EditorMode* EditorModeManager::Active() const noexcept {
    return active_ != nullptr ? active_->mode.Get() : nullptr;
}

void EditorModeManager::SetServices(Delegate<const PanelServices*()>&& services) noexcept {
    services_ = Move(services);
}

const PanelServices* EditorModeManager::Services() const noexcept {
    return services_.IsBound() ? services_.Execute() : nullptr;
}

void EditorModeManager::SetBlockQuery(Delegate<EditorModeBlock()>&& query) noexcept {
    blockQuery_ = Move(query);
}

EditorModeBlock EditorModeManager::Block() const noexcept {
    return blockQuery_.IsBound() ? blockQuery_.Execute() : EditorModeBlock::None;
}

void EditorModeManager::RequestUpdate() noexcept {
    Notify([this](EditorModeListener& listener) noexcept { listener.OnUpdateRequested(*this); });
}

void EditorModeManager::TakeGizmoMode(EditorViewportGizmoMode mode) noexcept {
    Notify([this, mode](EditorModeListener& listener) noexcept {
        listener.OnGizmoModeTaken(*this, Optional<EditorViewportGizmoMode>(mode));
    });
}

void EditorModeManager::ReturnGizmoMode() noexcept {
    Notify([this](EditorModeListener& listener) noexcept {
        listener.OnGizmoModeTaken(*this, Optional<EditorViewportGizmoMode>());
    });
}

Result<void> EditorModeManager::AddListener(EditorModeListener& listener) noexcept {
    for (const EditorModeListener* other : listeners_) {
        if (other == &listener) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return listeners_.TryPushBack(&listener);
}

void EditorModeManager::RemoveListener(EditorModeListener& listener) noexcept {
    for (usize at = 0; at < listeners_.Size(); ++at) {
        if (listeners_[at] != &listener) {
            continue;
        }

        // 알림이 목록을 도는 중이면 자리만 비우고 끝난 뒤 뺀다.
        if (notifying_ != 0) {
            listeners_[at] = nullptr;
        } else {
            (void)listeners_.TryRemoveAt(at);
        }

        return;
    }
}

void EditorModeManager::Release(uint64 handle) noexcept {
    if (calls_ != 0 || switching_ || notifying_ != 0) {
        Log::Fatal(LogEditorViewport,
                   "An editor mode registration was released from inside a call of the editor mode "
                   "'{Mode}'",
                   ActiveId());
    }

    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at]->handle != handle) {
            continue;
        }

        if (active_ == entries_[at].Get()) {
            (void)Switch(nullptr);
        }

        // 목록에서 먼저 뺀다. 모드 객체는 알림 뒤에 부순다 — 그 모드의 화면을 가진 관찰자가
        // OnModesChanged에서 뗀다. 모드의 소멸자가 관리자를 불러도 목록은 온전하다.
        const UniquePtr<Entry> gone = Move(entries_[at]);
        (void)entries_.TryRemoveAt(at);
        Notify([this](EditorModeListener& listener) noexcept { listener.OnModesChanged(*this); });
        return;
    }
}

EditorModeManager::Entry* EditorModeManager::FindHandle(uint64 handle) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->handle == handle) {
            return entry.Get();
        }
    }

    return nullptr;
}

Result<void> EditorModeManager::Switch(Entry* next) noexcept {
    if (next == active_) {
        return Result<void>::Success();
    }

    const auto fail = [this](const Entry& entry, ErrorCode error) noexcept {
        Log::Error(LogEditorViewport, "The editor mode '{Mode}' could not be started ({Error})",
                   entry.id.View(), ErrorCodeName(error));
        Notify([this, &entry, error](EditorModeListener& listener) noexcept {
            listener.OnModeActivationFailed(*this, entry.id.View(), error);
        });
        return Result<void>::Failure(error);
    };

    const PanelServices* services = Services();
    if (next != nullptr && (services == nullptr || Block() == EditorModeBlock::NoLevel)) {
        return fail(*next, ErrorCode::NotReady);
    }

    // 객체를 만들지 못하면 앞 모드를 그대로 둔다.
    switching_ = true;
    if (next != nullptr && !next->mode) {
        auto made = next->make.Execute(allocator_);
        const ErrorCode error = !made           ? made.Error()
                                : !made.Value() ? ErrorCode::InvalidArgument
                                                : ErrorCode::None;
        if (error != ErrorCode::None) {
            switching_ = false;
            return fail(*next, error);
        }

        next->mode = Move(made.Value());
    }

    const Entry* previous = active_;
    // Selection에서도 알린다. 선택을 끄던 gizmo의 Transaction이 열린 채 다음 모드가 시작하지
    // 않는다.
    EditorMode* leaving = Active();
    Notify([this, leaving](EditorModeListener& listener) noexcept {
        listener.OnActiveModeLeaving(*this, leaving);
    });
    if (leaving != nullptr) {
        leaving->Exit();
        active_ = nullptr;
    }

    Result<void> entered = Result<void>::Success();
    if (next != nullptr) {
        entered = next->mode->Enter(*services);
        if (entered) {
            active_ = next;
        }
    }

    switching_ = false;
    if (active_ != previous) {
        const StringView previousId = previous != nullptr ? previous->id.View() : SelectionModeId;
        Notify([this, previousId](EditorModeListener& listener) noexcept {
            listener.OnActiveModeChanged(*this, previousId);
        });
    }

    return entered ? Result<void>::Success() : fail(*next, entered.Error());
}

void EditorModeManager::ApplyPending() noexcept {
    if (!pending_ || switching_ || notifying_ != 0) {
        return;
    }

    pending_ = false;
    // 실패는 Switch가 로그와 관찰자에 알린다.
    (void)Switch(pendingHandle_ != 0 ? FindHandle(pendingHandle_) : nullptr);
}

template <typename Call>
void EditorModeManager::Notify(const Call& call) noexcept {
    ++notifying_;
    const usize count = listeners_.Size();
    for (usize at = 0; at < count; ++at) {
        if (EditorModeListener* listener = listeners_[at]) {
            call(*listener);
        }
    }

    --notifying_;
    if (notifying_ == 0) {
        for (usize at = listeners_.Size(); at > 0; --at) {
            if (listeners_[at - 1] == nullptr) {
                (void)listeners_.TryRemoveAt(at - 1);
            }
        }
    }
}

} // namespace rocks::editor
