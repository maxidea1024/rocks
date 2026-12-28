#include <UiWindowHost/Window/UiWindowSet.h>

#include "UiWindowChildService.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <UiWindowHost/WindowHostLog.h>

// UiWindowSet의 자식 창 몫이다(Docs/Design/UiToolkit 33.27절 — UE
// FSlateApplication::AddWindowAsNativeChild와 CalculatePopupWindowPosition).
namespace rocks::ui {

namespace {

// 자식 창 client 크기 상한이다(논리 픽셀 — 정수로 바꿀 때 넘치지 않게).
constexpr float ChildMaxDimension = 16384.0f;
// 놓을 자리의 상한이다(물리 픽셀). 밖의 점은 어차피 작업 영역 안으로 민다.
constexpr float ChildMaxOffset = 1.0e6f;

int32 ToChildPixel(float value) noexcept {
    return static_cast<int32>(math::Clamp(value, -ChildMaxOffset, ChildMaxOffset));
}

bool IsChildSize(Vec2 size) noexcept {
    return math::IsFinite(size.x) && math::IsFinite(size.y) && size.x >= 1 && size.y >= 1 &&
           size.x <= ChildMaxDimension && size.y <= ChildMaxDimension;
}

// 가장 작은 크기는 0(제한 없음)이거나 창보다 크지 않아야 한다.
bool IsChildMinimum(Vec2 minimum, Vec2 size) noexcept {
    return math::IsFinite(minimum.x) && math::IsFinite(minimum.y) && minimum.x >= 0 &&
           minimum.y >= 0 && minimum.x <= size.x && minimum.y <= size.y;
}

// [low, high) 안에 길이 extent를 둔다. 안에 다 들지 않으면 low에 맞춘다.
int32 SlideInto(int32 start, int32 extent, int32 low, int32 high) noexcept {
    return math::Max(low, math::Min(start, high - extent));
}

// 점 at(연 창의 client 픽셀)의 오른쪽 아래에 size를 둔다. 오른쪽이 모자라고 왼쪽에 들면 왼쪽이다.
IntVec2 PlaceBeside(IntVec2 at, IntVec2 size, const IntRect& area) noexcept {
    int32 x = at.x;
    if (x + size.x > area.max.x && at.x - size.x >= area.min.x) {
        x = at.x - size.x;
    }

    return {SlideInto(x, size.x, area.min.x, area.max.x),
            SlideInto(at.y, size.y, area.min.y, area.max.y)};
}

} // namespace

Result<void> UiWindowSet::AttachChildService(UiWindow& window) noexcept {
    auto service = SharedPtr<UiWindowChildService>::TryMake(allocator_, *this, window);
    if (!service) {
        return Result<void>::Failure(service.Error());
    }

    window.child_ = service.Value();
    return window.app_.SetChildWindowService(service.Value());
}

Optional<IntVec2> UiWindowSet::ChildPosition(const UiWindow& owner, Vec2 beside,
                                             Vec2 size) const noexcept {
    const platform::Window& window = *owner.window_;
    const float scale = window.DpiScale();
    // UI 좌표는 client 픽셀이고 창 크기는 논리 픽셀이다.
    const IntVec2 at{ToChildPixel(beside.x), ToChildPixel(beside.y)};
    const IntVec2 extent{ToChildPixel(math::Ceil(size.x * scale)),
                         ToChildPixel(math::Ceil(size.y * scale))};
    auto area = window.WorkAreaAt(at);
    auto desktop = area ? window.ClientToDesktop(PlaceBeside(at, extent, area.Value()))
                        : Result<IntVec2>::Failure(area.Error());
    if (desktop) {
        return desktop.Value();
    }

    Log::Debug(LogUiWindowHost, "A child window is centered on its owner ({Error})",
               ErrorCodeName(desktop.Error()));
    return {};
}

Result<ChildWindowId> UiWindowSet::AddChildWindow(ChildWindowRequest&& request,
                                                  const SharedPtr<Element>& content,
                                                  UiWindow& owner) noexcept {
    using Added = Result<ChildWindowId>;
    if (!IsFreeContent(content) || !IsChildSize(request.size) ||
        !IsChildMinimum(request.minSize, request.size) ||
        (request.beside &&
         !(math::IsFinite(request.beside->x) && math::IsFinite(request.beside->y)))) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    if (owner.slot_.IsNull() || windows_.Find(owner.slot_) == nullptr || owner.removePending_) {
        return Added::Failure(ErrorCode::NotFound);
    }

    String title(allocator_);
    if (auto resolved = ResolveOwnedTitle(owner, request.title, title); !resolved) {
        return Added::Failure(resolved.Error());
    }

    const Optional<IntVec2> position =
        request.beside ? ChildPosition(owner, *request.beside, request.size) : Optional<IntVec2>{};
    auto made = MakeOwnedWindow({.title = title.View(),
                                 .width = static_cast<uint32>(math::Ceil(request.size.x)),
                                 .height = static_cast<uint32>(math::Ceil(request.size.y)),
                                 .minimumWidth = static_cast<uint32>(request.minSize.x),
                                 .minimumHeight = static_cast<uint32>(request.minSize.y),
                                 .resizable = request.resizable,
                                 .visible = !windowsHidden_,
                                 .useDesktopPosition = position.HasValue(),
                                 .desktopPosition = position ? *position : IntVec2{},
                                 .frame = owner.window_->Frame(),
                                 .icons = windowIcons_,
                                 .owner = owner.window_.Get(),
                                 .minimizable = false,
                                 .maximizable = request.resizable && request.maximizable,
                                 .centerOnOwner = true});
    if (!made) {
        return Added::Failure(made.Error());
    }

    // 자리를 먼저 잡는다. 창을 더한 뒤에는 실패하지 않는다.
    if (auto reserved = children_.TryReserve(children_.Size() + 1); !reserved) {
        return Added::Failure(reserved.Error());
    }

    auto added = AddWindow(Move(made.Value()), content, request.title, false, MainMenuFactory{});
    if (!added) {
        return Added::Failure(added.Error());
    }

    UiWindow& child = *added.Value();
    // OS 창은 이미 이 제목이다.
    child.shownTitle_ = Move(title);
    const ChildWindowId id = nextChildId_++;
    (void)children_.TryPushBack({.id = id,
                                 .window = child.slot_,
                                 .owner = owner.slot_,
                                 .onClosed = Move(request.onClosed)});
    // 모달이 떠 있으면 새 창도 막힌다.
    UpdateBlockedWindows();
    if (!IsInputBlocked(child)) {
        RevealWindow(child);
    }

    return Added::Success(id);
}

UiWindowSet::ChildEntry* UiWindowSet::FindOpenChild(ChildWindowId id) noexcept {
    for (ChildEntry& entry : children_) {
        if (entry.id == id && !entry.closing) {
            return &entry;
        }
    }

    return nullptr;
}

UiWindow* UiWindowSet::FindChildWindow(ChildWindowId id) noexcept {
    const ChildEntry* entry = FindOpenChild(id);
    auto* window = entry != nullptr ? windows_.Find(entry->window) : nullptr;
    return window != nullptr ? window->Get() : nullptr;
}

Result<void> UiWindowSet::CloseChildWindow(ChildWindowId id) noexcept {
    ChildEntry* entry = FindOpenChild(id);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 창을 부수는 중이어도(내용이 창을 쥔 객체를 부순다) 사라질 객체를 부르지 않게 알림을 거둔다.
    entry->onClosed = {};
    auto* window = windows_.Find(entry->window);
    if (window == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 창 자신의 입력 콜백 안에서 부를 수 있으므로 다음 Step 앞에서 뺀다.
    entry->closing = true;
    (*window)->removePending_ = true;
    return Result<void>::Success();
}

Result<void> UiWindowSet::RevealChildWindow(ChildWindowId id) noexcept {
    UiWindow* window = FindChildWindow(id);
    if (window == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (IsInputBlocked(*window)) {
        BringModalToFront();
    } else {
        RevealWindow(*window);
    }

    return Result<void>::Success();
}

void UiWindowSet::RemoveOwnedChildren(SlotHandle owner) noexcept {
    for (usize i = children_.Size(); i > 0; --i) {
        // 빼는 동안의 알림이 배열을 줄일 수 있다.
        if (i - 1 >= children_.Size() || children_[i - 1].owner != owner) {
            continue;
        }

        // 함께 빠지는 연 창을 앞으로 가져오지 않는다.
        children_[i - 1].owner = {};
        RemoveAt(children_[i - 1].window);
    }
}

bool UiWindowSet::IsChildWindow(SlotHandle slot) const noexcept {
    for (const ChildEntry& entry : children_) {
        if (entry.window == slot) {
            return !slot.IsNull();
        }
    }

    return false;
}

void UiWindowSet::ConfirmChildEdits(SlotHandle slot) noexcept {
    for (usize i = children_.Size(); i > 0; --i) {
        // 확정하는 동안의 알림이 배열을 바꿀 수 있다.
        if (i - 1 < children_.Size() && children_[i - 1].owner == slot) {
            ConfirmChildEdits(children_[i - 1].window);
        }
    }

    if (!IsChildWindow(slot)) {
        return;
    }

    // 팝업의 편집이 먼저다. 팝업이 닫히며 초점을 돌려준 칸은 그다음에 확정한다.
    if (auto* window = windows_.Find(slot)) {
        (*window)->app_.DismissPopups();
    }

    if (auto* window = windows_.Find(slot)) {
        (void)(*window)->app_.SetFocus(0, {});
    }
}

bool UiWindowSet::PrepareChildClose(SlotHandle slot) noexcept {
    ConfirmChildEdits(slot);
    // 확정이 창을 닫았거나 물음 모달을 열었을 수 있다.
    auto* window = windows_.Find(slot);
    if (window == nullptr || (*window)->removePending_) {
        return false;
    }

    // 끝내기는 모든 창에 닫기를 요청한다. 주 창의 물음이 끝내기를 거둘 수 있으므로 자식 창은 남겨
    // 둔다. 정말 끝나면 집합과 함께 빠진다.
    const UiWindow* const primary = Primary();
    const bool quitting =
        IsChildWindow(slot) && primary != nullptr && primary->window_->IsCloseRequested();
    if (!quitting && !IsInputBlocked(**window)) {
        return true;
    }

    (*window)->window_->ClearCloseRequest();
    return false;
}

ChildWindowId UiWindowSet::StartChildRemoval(SlotHandle slot, SlotHandle& owner) noexcept {
    for (ChildEntry& entry : children_) {
        if (entry.window == slot) {
            entry.window = {};
            owner = entry.owner;
            return entry.id;
        }
    }

    return 0;
}

Delegate<void()> UiWindowSet::FinishChildRemoval(ChildWindowId id) noexcept {
    for (usize i = 0; i < children_.Size(); ++i) {
        if (children_[i].id != id) {
            continue;
        }

        Delegate<void()> closed = Move(children_[i].onClosed);
        // 있는 자리라 실패하지 않는다.
        (void)children_.TryRemoveAt(i);
        return closed;
    }

    return {};
}

} // namespace rocks::ui
