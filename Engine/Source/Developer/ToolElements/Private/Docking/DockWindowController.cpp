#include <ToolElements/Docking/DockWindowController.h>
#include <ToolElements/ToolElementsLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <UiFramework/Window/WindowTitleBar.h>

namespace rocks::ui {

namespace {

Result<IntVec2> DesktopPoint(const platform::Window& window, Vec2 point) noexcept {
    IntVec2 client;
    if (!math::TryTruncToInt32(point.x, client.x) || !math::TryTruncToInt32(point.y, client.y)) {
        return Result<IntVec2>::Failure(ErrorCode::InvalidArgument);
    }

    return window.ClientToDesktop(client);
}

Result<IntVec2> PreviewSize(Vec2 size) noexcept {
    IntVec2 pixels;
    if (!math::TryTruncToInt32(math::Ceil(size.x), pixels.x) ||
        !math::TryTruncToInt32(math::Ceil(size.y), pixels.y) || pixels.x <= 0 || pixels.y <= 0) {
        return Result<IntVec2>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<IntVec2>::Success(pixels);
}

// 끌기 미리보기를 그리는 오프스크린 바탕색이다(이전 직접 읽기 경로와 같은 색).
constexpr LinearColor PreviewClear{0.025f, 0.03f, 0.04f, 1};
// 끌기 미리보기 창의 불투명도(0–255)다.
constexpr uint8 PreviewAlpha = 170;
// 닫힌 자리가 없는 탭을 여는 새 창의 내용 크기다(UE FTabManager FallbackWindowSize).
constexpr Vec2 FallbackTabWindowSize{1000, 600};

} // namespace

DockWindowController::DockWindowController(Allocator& allocator, UiWindowSet& windows) noexcept
    : allocator_(allocator), windows_(windows), entries_(allocator) {
}

DockWindowController::~DockWindowController() noexcept {
    // OS가 owner와 함께 owned 창을 부수므로 집 창보다 떠난 창을 먼저 뺀다. 집합은 주 창을 마지막에
    // 부수므로 주 창에서 떠난 창은 집합에 남겨 둔다.
    for (usize index = 0; index < entries_.Size(); ++index) {
        Entry& entry = *entries_[index];
        if (entry.IsHome() && !entry.window->IsPrimary()) {
            DetachHome(entry);
            // 떠난 창을 빼면 뒤 항목이 당겨진다.
            index = MaxSize;
        }
    }

    while (!entries_.IsEmpty()) {
        RemoveEntry(entries_.Size() - 1);
    }

    if (listening_) {
        windows_.RemoveListener(*this);
    }
}

Result<void> DockWindowController::Attach(UiWindow& window, const SharedPtr<DockManager>& area,
                                          WindowOpened&& opened) noexcept {
    if (Find(window) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return AttachEntry(window, area, nullptr, Move(opened));
}

Result<void> DockWindowController::AttachEntry(UiWindow& window, const SharedPtr<DockManager>& area,
                                               Entry* home, WindowOpened&& opened) noexcept {
    if (!listening_) {
        if (auto added = windows_.AddListener(*this); !added) {
            return added;
        }

        listening_ = true;
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, *this);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Entry* entry = made.Value().Get();
    entry->window = &window;
    entry->area = area;
    entry->home = home != nullptr ? home : entry;
    entry->opened = Move(opened);
    if (auto stored = entries_.TryPushBack(Move(made.Value())); !stored) {
        return stored;
    }

    area->SetTabGroup(entry->home);
    area->SetWindowHitTest(
        DockWindowHitTest::CreateLambda([this, entry](Vec2 point, Vec2& client) noexcept {
            return FindArea(*entry, point, client);
        }));
    area->SetOnExternalDrop(
        Delegate<void(StringView, Vec2)>::CreateLambda([this, entry](StringView id, Vec2) noexcept {
            // 대상 창이나 스왑 체인을 만들지 못하면 패널은 원래 창에 남는다(원인은 경고로).
            if (auto floated = FloatTab(*entry, id); !floated) {
                Log::Warning(LogToolElements,
                             "The tab '{Tab}' could not float into its own window ({Error}); it "
                             "stays docked",
                             id, ErrorCodeName(floated.Error()));
            }
        }));
    return Result<void>::Success();
}

void DockWindowController::RemoveEntry(usize index) noexcept {
    DockManager& area = *entries_[index]->area;
    area.SetOnExternalDrop({});
    area.SetWindowHitTest({});
    area.SetTabGroup(nullptr);
    (void)entries_.TryRemoveAt(index, 1);
}

void DockWindowController::DetachHome(Entry& home) noexcept {
    for (usize index = 0; index < entries_.Size();) {
        Entry& entry = *entries_[index];
        if (entry.home != &home || entry.IsHome()) {
            ++index;
            continue;
        }

        CloseTabsOf(entry);
        UiWindow& window = *entry.window;
        // 창을 빼는 알림이 항목을 다시 찾지 않게 먼저 지운다.
        RemoveEntry(index);
        windows_.Remove(window);
        // 창을 빼는 동안 목록이 바뀌었을 수 있다.
        index = 0;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].Get() == &home) {
            RemoveEntry(index);
            return;
        }
    }
}

void DockWindowController::Detach(UiWindow& home) noexcept {
    if (Entry* entry = Find(home); entry != nullptr && entry->IsHome()) {
        DetachHome(*entry);
    }
}

void DockWindowController::CloseTabsOf(Entry& entry) noexcept {
    entry.area->CloseWindowTabs();
    if (auto returned = ReturnTabs(entry); !returned) {
        Log::Error(LogToolElements,
                   "The tabs of a floating window could not return to the window they came from "
                   "({Error}); they stay closed until that window opens again",
                   ErrorCodeName(returned.Error()));
    }
}

void DockWindowController::CloseFloatingWindows(UiWindow& home) noexcept {
    Entry* owner = Find(home);
    if (owner == nullptr) {
        return;
    }

    // 탭을 닫는 동안 치던 값이 확정되며 창이 열리거나 닫힐 수 있어 자리 index로 걷는다.
    for (usize index = 0; index < entries_.Size(); ++index) {
        Entry& entry = *entries_[index];
        if (entry.home == owner->home && !entry.IsHome()) {
            CloseTabsOf(entry);
        }
    }

    // 아직 열지 않은 창도 열지 않는다(놓은 내용의 탭을 만들게 된다).
    owner->home->records.Clear();
}

usize DockWindowController::FloatingWindowCount(const UiWindow& home) const noexcept {
    const Entry* owner = FindHome(home);
    usize count = 0;
    for (const UniquePtr<Entry>& entry : entries_) {
        count += owner != nullptr && entry->home == owner && !entry->IsHome() ? 1u : 0u;
    }

    return count;
}

UiWindow* DockWindowController::FloatingWindow(const UiWindow& home, usize index) const noexcept {
    const Entry* owner = FindHome(home);
    for (const UniquePtr<Entry>& entry : entries_) {
        if (owner == nullptr || entry->home != owner || entry->IsHome()) {
            continue;
        }

        if (index == 0) {
            return entry->window;
        }

        --index;
    }

    return nullptr;
}

DockManager* DockWindowController::FindTabArea(const UiWindow& home, StringView id) const noexcept {
    const Entry* entry = FindTab(FindHome(home), id, false);
    return entry != nullptr ? entry->area.Get() : nullptr;
}

DockWindowController::Entry* DockWindowController::Find(const UiWindow& window) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->window == &window) {
            return entry.Get();
        }
    }

    return nullptr;
}

DockWindowController::Entry* DockWindowController::FindHome(const UiWindow& window) const noexcept {
    const Entry* entry = Find(window);
    return entry != nullptr ? entry->home : nullptr;
}

DockWindowController::Entry* DockWindowController::FindTab(const Entry* home, StringView id,
                                                           bool open) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (home == nullptr || entry->home != home) {
            continue;
        }

        if (open ? entry->area->IsOpen(id) : entry->area->FindTabInfo(id).HasValue()) {
            return entry.Get();
        }
    }

    return nullptr;
}

void DockWindowController::ShowWindow(Entry& entry) noexcept {
    if (!windows_.AreWindowsHidden()) {
        entry.window->NativeWindow().ShowAndActivate();
    }
}

Result<UniquePtr<platform::Window>>
DockWindowController::MakeWindow(const platform::WindowDesc& desc) noexcept {
    return makeWindow_.IsBound() ? makeWindow_.Execute(allocator_, desc)
                                 : platform::Window::Create(allocator_, desc);
}

Result<void> DockWindowController::Entry::InvokeTab(StringView id) noexcept {
    if (const Entry* found = owner.FindTab(this, id, true); found == this) {
        // 집 영역의 탭은 창을 앞으로 내지 않는다(뒤에서 도는 일이 탭을 보여도 초점을 뺏지 않는다).
        return area->ActivateTab(id);
    }

    auto shown = owner.RevealTab(*window, id);
    if (shown && !shown.Value()) {
        shown = owner.RestoreFloatingTab(*window, id);
    }

    if (!shown || shown.Value()) {
        return shown ? Result<void>::Success() : Result<void>::Failure(shown.Error());
    }

    if (area->CanRestoreTab(id)) {
        return area->OpenTab(id);
    }

    return owner.OpenTabInNewWindow(*window, id, FallbackTabWindowSize);
}

Result<bool> DockWindowController::Entry::ShowTab(StringView id) noexcept {
    const Entry* const found = owner.FindTab(this, id, false);
    return found != nullptr ? found->area->ShowInPlace(id)
                            : Result<bool>::Failure(ErrorCode::NotFound);
}

bool DockWindowController::Entry::IsTabOpen(StringView id) const noexcept {
    return owner.FindTab(this, id, true) != nullptr;
}

bool DockWindowController::Entry::IsTabActive(StringView id) const noexcept {
    const Entry* found = owner.FindTab(this, id, true);
    return found != nullptr && found->area->IsActive(id);
}

Result<bool> DockWindowController::Entry::CloseTab(StringView id) noexcept {
    return owner.CloseTab(*window, id);
}

bool DockWindowController::Entry::FlashTab(StringView id) noexcept {
    const Entry* found = owner.FindTab(this, id, true);
    return found != nullptr && found->area->FlashTab(id);
}

DockManager* DockWindowController::Entry::FindTabArea(StringView id) noexcept {
    const Entry* found = owner.FindTab(this, id, false);
    return found != nullptr ? found->area.Get() : nullptr;
}

SharedPtr<DockManager> DockWindowController::FindArea(Entry& source, Vec2 point,
                                                      Vec2& clientPoint) noexcept {
    auto desktop = DesktopPoint(source.window->NativeWindow(), point);
    if (!desktop) {
        return {};
    }

    for (const UniquePtr<Entry>& other : entries_) {
        // 탭은 자기 집의 영역에만 놓인다(UE FDockingDragOperation::CanDockInNode).
        if (other->home != source.home) {
            continue;
        }

        platform::Window& window = other->window->NativeWindow();
        if (window.IsCloseRequested() || !window.IsAtDesktopPoint(desktop.Value())) {
            continue;
        }

        auto local = window.DesktopToClient(desktop.Value());
        if (!local) {
            return {};
        }

        const Vec2 position(static_cast<float>(local.Value().x),
                            static_cast<float>(local.Value().y));
        // 앞에 없는 문서 탭 안의 영역은 자리만 남아 있다. 보이지 않는 곳에는 놓지 못한다.
        const SharedPtr<Element>& root = other->window->App().GetRoot();
        if (root && other->area->IsInputPathActive(*root, false, false) &&
            other->area->GetGeometry().Contains(position)) {
            clientPoint = position;
            return other->area;
        }
    }

    return {};
}

Result<void> DockWindowController::FloatTab(Entry& source, StringView id) noexcept {
    FloatingTabPreview preview;
    if (!source.area->GetFloatingPreview(preview)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    platform::Window& sourceWindow = source.window->NativeWindow();
    auto desktop = DesktopPoint(sourceWindow, preview.origin);
    auto size = PreviewSize(preview.size);
    if (!desktop || !size) {
        return Result<void>::Failure(!desktop ? desktop.Error() : size.Error());
    }

    // 미리보기 크기·위치는 창 좌표(물리 픽셀)다. 창 자리는 논리 크기와 물리 위치로 넘긴다.
    const float scale = sourceWindow.DpiScale();
    return OpenTabWindow(source, id,
                         {.size = {static_cast<float>(size.Value().x) / scale,
                                   static_cast<float>(size.Value().y) / scale},
                          .desktop = desktop.Value()});
}

Result<void> DockWindowController::OpenTabInNewWindow(UiWindow& home, StringView id,
                                                      Vec2 size) noexcept {
    Entry* source = FindHome(home);
    if (source == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (FindTab(source, id, true) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!source->area->FindTabInfo(id).HasValue()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!math::IsFinite(size.x) || !math::IsFinite(size.y) || size.x <= 0 || size.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return OpenTabWindow(*source, id, {.size = size, .centered = true});
}

Result<bool> DockWindowController::RevealTab(UiWindow& home, StringView id) noexcept {
    Entry* entry = FindTab(FindHome(home), id, true);
    if (entry == nullptr) {
        return Result<bool>::Success(false);
    }

    if (auto activated = entry->area->ActivateTab(id); !activated) {
        return Result<bool>::Failure(activated.Error());
    }

    ShowWindow(*entry);
    return Result<bool>::Success(true);
}

Result<bool> DockWindowController::RestoreFloatingTab(UiWindow& home, StringView id) noexcept {
    Entry* entry = FindTab(FindHome(home), id, false);
    if (entry == nullptr || entry->area->IsOpen(id)) {
        return Result<bool>::Success(false);
    }

    if (entry->IsHome()) {
        const usize record = FindRecord(*entry, id);
        if (record == MaxSize) {
            return Result<bool>::Success(false);
        }

        auto opened = OpenRecord(*entry, record, id);
        return opened ? Result<bool>::Success(true) : Result<bool>::Failure(opened.Error());
    }

    if (auto opened = entry->area->OpenTab(id); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    ShowWindow(*entry);
    return Result<bool>::Success(true);
}

Result<bool> DockWindowController::DrawAttention(UiWindow& home, StringView id) noexcept {
    auto revealed = RevealTab(home, id);
    if (!revealed || !revealed.Value()) {
        return revealed;
    }

    if (const Entry* entry = FindTab(FindHome(home), id, true)) {
        (void)entry->area->FlashTab(id);
    }

    return revealed;
}

bool DockWindowController::IsTabOpen(const UiWindow& home, StringView id) const noexcept {
    return FindTab(FindHome(home), id, true) != nullptr;
}

Result<bool> DockWindowController::CloseTab(UiWindow& home, StringView id) noexcept {
    const Entry* entry = FindTab(FindHome(home), id, true);
    if (entry == nullptr) {
        return Result<bool>::Success(false);
    }

    if (auto closed = entry->area->CloseTab(id); !closed) {
        return Result<bool>::Failure(closed.Error());
    }

    return Result<bool>::Success(true);
}

Result<DockWindowController::Entry*>
DockWindowController::OpenAreaWindow(Entry& source, StringView id,
                                     const TabWindowPlacement& placement) noexcept {
    using Opened = Result<Entry*>;
    platform::Window& sourceWindow = source.window->NativeWindow();
    // 떠 있는 탭 창도 에디터 창처럼 직접 그린 테두리다(UE 떠 있는 탭 창의 SWindow 제목 막대). 내용
    // (도킹 영역)이 미리보기 자리에 오도록 창은 테두리 여백과 제목 막대만큼 크고 위·왼쪽으로
    // 놓는다(UE SWindow::GetWindowSizeFromClientSize). 제목 높이는 실제 제목 글자로 잰다.
    const WindowStyle& frameStyle =
        source.area->FindStyle<WindowStyle>(WindowStyleName, DefaultWindowStyle());
    // 제목은 탭의 표시 이름이다(Docs/Design/Localization 9.2d절 LZ2d3 — 창이 그 언어로 푼다).
    // 이름 없이 등록한 탭은 id를 실행 중 값으로 쓴다.
    const Text* name = source.area->DisplayName(id);
    const Text title = name != nullptr ? name->Clone() : Text::FromValue(id);
    if (!title.IsValid()) {
        return Opened::Failure(ErrorCode::OutOfMemory);
    }

    // 제목 높이를 재지 못하면 제목 없는 막대 높이로 연다(메모리 부족만 실패).
    float titleHeight = 0;
    auto label = windows_.MakeTitle(title, frameStyle.title.font);
    if (!label) {
        if (label.Error() == ErrorCode::OutOfMemory) {
            return Opened::Failure(label.Error());
        }

        Log::Warning(LogToolElements,
                     "The floating window title could not be measured: {Error}; the title bar "
                     "reserves no title height",
                     ErrorCodeName(label.Error()));
    } else if (label.Value()) {
        titleHeight = label.Value()->GetDesiredSize().y;
        if (titleHeight <= 0) {
            (void)label.Value()->Prepass(1);
            titleHeight = label.Value()->GetDesiredSize().y;
        }
    }

    const Vec4 inset = frameStyle.borderPadding + frameStyle.contentPadding;
    const float barHeight = WindowTitleBar::DesiredHeight(frameStyle, titleHeight);
    platform::WindowDesc desc;
    // OS 제목도 처음부터 표시 이름이다(첫 Step 전 작업 표시줄에 id가 보이지 않게 — 원래 창의
    // 언어로 푼다, 실패는 ResolveDisplayText가 Error를 남기고 원문 패턴).
    String shownTitle(allocator_);
    if (auto shown = source.area->ResolveDisplayText(title, shownTitle);
        !shown && shown.Error() == ErrorCode::OutOfMemory) {
        return Opened::Failure(shown.Error());
    }

    desc.title = shownTitle.IsEmpty() ? id : shownTitle.View();
    // 크기는 논리 크기(창이 놓인 모니터의 DPI로 키운다), desktopPosition은 물리 픽셀이다(19.2절).
    // 테두리·제목 막대도 논리 크기다.
    const float scale = sourceWindow.DpiScale();
    const Vec2 frame{inset.x + inset.z, inset.y + inset.w + barHeight};
    // 창 전체 크기로 받은 자리는 내용 크기로 바꿔 셈한다.
    Vec2 content = placement.wholeWindow ? Vec2(math::Max(placement.size.x - frame.x, 1.0f),
                                                math::Max(placement.size.y - frame.y, 1.0f))
                                         : placement.size;
    IntVec2 desktop = placement.desktop;
    if (placement.centered) {
        // UE EAutoCenter::PreferredWorkArea — source 창 가운데 점이 놓인 모니터 작업 영역 가운데다.
        // 작업 영역보다 크면 그 축을 줄인다.
        const IntVec2 middle{static_cast<int32>(sourceWindow.Width() / 2),
                             static_cast<int32>(sourceWindow.Height() / 2)};
        auto work = sourceWindow.WorkAreaAt(middle);
        auto origin = work ? sourceWindow.ClientToDesktop(work.Value().min)
                           : Result<IntVec2>::Failure(work.Error());
        if (!origin) {
            return Opened::Failure(origin.Error());
        }

        const Vec2 area{static_cast<float>(work.Value().max.x - work.Value().min.x) / scale,
                        static_cast<float>(work.Value().max.y - work.Value().min.y) / scale};
        content.x = math::Min(content.x, math::Max(area.x - frame.x, 1.0f));
        content.y = math::Min(content.y, math::Max(area.y - frame.y, 1.0f));
        const Vec2 offset{(area.x - content.x - frame.x) * 0.5f,
                          (area.y - content.y - frame.y) * 0.5f};
        // desktop은 독 영역 내용 왼쪽 위다(아래 창 위치 셈과 같은 기준).
        desktop = {origin.Value().x + static_cast<int32>((offset.x + inset.x) * scale),
                   origin.Value().y + static_cast<int32>((offset.y + inset.y + barHeight) * scale)};
    }

    desc.width = static_cast<uint32>(content.x + frame.x);
    desc.height = static_cast<uint32>(content.y + frame.y);
    desc.positionClientOrigin = true;
    desc.useDesktopPosition = true;
    // 있던 자리에 다시 여는 창은 창 전체의 자리와 크기를 그대로 쓴다(33.25절).
    const bool inPlace = placement.wholeWindow && !placement.centered;
    if (inPlace) {
        desc.width = static_cast<uint32>(math::Round(placement.size.x));
        desc.height = static_cast<uint32>(math::Round(placement.size.y));
        desc.desktopPosition = placement.desktop;
        desc.requireOnScreen = true;
        desc.centerOnOwner = true;
    } else {
        desc.desktopPosition = {desktop.x - static_cast<int32>(inset.x * scale),
                                desktop.y - static_cast<int32>((inset.y + barHeight) * scale)};
    }

    desc.initiallyMaximized = placement.maximized;
    desc.frame = platform::WindowFrame::Custom;
    desc.visible = !windows_.AreWindowsHidden();
    desc.icons = windows_.WindowIcons();
    // 떠 있는 탭 창은 집 창이 OS owner다(UE FTabManager는 자기 편집기 창의 native child로 연다 — 집
    // 창 위에 있고 작업 표시줄 단추가 없다, 33.19·33.24절). 집 창은 떠난 창보다 오래 산다.
    desc.owner = &source.home->window->NativeWindow();

    auto window = MakeWindow(desc);
    // 직접 그린 테두리를 지원하지 않는 플랫폼은 OS 테두리로 연다.
    if (!window && window.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        if (!inPlace) {
            desc.width = static_cast<uint32>(content.x);
            desc.height = static_cast<uint32>(content.y);
            desc.desktopPosition = desktop;
        }

        window = MakeWindow(desc);
    }

    if (!window) {
        return Opened::Failure(window.Error());
    }

    // 탭은 할당자가 같은 영역 사이에서만 옮겨진다. 집 영역은 편집기 모듈이 자기 할당자로 만들어 이
    // 제어의 것과 다를 수 있다(Docs/Design/UiToolkit 33.24절 1).
    Allocator& areaAllocator = source.area->GetAllocator();
    auto area = SharedPtr<DockManager>::TryMake(areaAllocator, areaAllocator, DockTabMode::Dockable,
                                                source.area->GetTabLook());
    if (!area) {
        return Opened::Failure(area.Error());
    }

    // 떼어 낸 창의 탭 머리도 같은 셰이퍼로 툴팁을 단다.
    area.Value()->SetTextShaper(source.area->GetTextShaper());
    // 떠 있는 창의 왼쪽 위 탭 줄은 창을 끄는 손잡이라 숨기지 못한다(33.20절).
    area.Value()->SetFloatingWindow(true);

    auto added = windows_.Add(Move(window.Value()), area.Value(), title);
    if (!added) {
        return Opened::Failure(added.Error());
    }

    auto attached = AttachEntry(*added.Value(), area.Value(), source.home, {});
    if (attached && source.home->opened.IsBound()) {
        attached = source.home->opened.Execute(*added.Value());
    }

    // 아직 그리지 않은 창이므로 바로 뺀다(OnWindowRemoved가 항목을 지운다).
    if (!attached) {
        windows_.Remove(*added.Value());
        return Opened::Failure(attached.Error());
    }

    return Opened::Success(Find(*added.Value()));
}

Result<void> DockWindowController::OpenTabWindow(Entry& source, StringView id,
                                                 const TabWindowPlacement& placement) noexcept {
    auto window = OpenAreaWindow(source, id, placement);
    if (!window) {
        return Result<void>::Failure(window.Error());
    }

    // 닫힌 탭(새 창 열기)은 닫힌 채 옮겨 새 창에서 연다.
    DockManager& area = *window.Value()->area;
    const bool wasOpen = source.area->IsOpen(id);
    auto attached = source.area->TransferTabTo(id, area);
    if (attached && !wasOpen) {
        attached = area.OpenTab(id);
        // 열지 못한 탭은 원래 영역으로 돌린다(닫힌 채).
        if (!attached) {
            (void)area.TransferTabTo(id, *source.area);
        }
    }

    if (!attached) {
        windows_.Remove(*window.Value()->window);
    }

    return attached;
}

void DockWindowController::ResetDragImage(Entry& entry) noexcept {
    entry.dragImage.Reset();
    entry.previewGesture = 0;
}

Result<void> DockWindowController::UpdateDragImage(Entry& entry) noexcept {
    FloatingTabPreview preview;
    // 창을 숨기는 집합은 끌기 미리보기 창도 띄우지 않는다(UiToolkit 33.23절).
    if (windows_.AreWindowsHidden() || !entry.area->GetFloatingPreview(preview)) {
        ResetDragImage(entry);
        return Result<void>::Success();
    }

    platform::Window& window = entry.window->NativeWindow();
    auto position = DesktopPoint(window, preview.origin);
    if (!position) {
        return Result<void>::Failure(position.Error());
    }

    if (entry.previewGesture == preview.gesture) {
        if (entry.dragImage && entry.previewPosition != position.Value()) {
            entry.dragImage->MoveTo(position.Value());
            entry.previewPosition = position.Value();
        }

        return Result<void>::Success();
    }

    // 처음 창 밖으로 나온 시점에만 픽셀을 읽는다. 이후에는 네이티브 창의 위치만 바꾼다.
    entry.dragImage.Reset();
    entry.previewGesture = preview.gesture;
    auto size = PreviewSize(preview.size);
    if (!size) {
        return Result<void>::Failure(size.Error());
    }

    VectorImageAtlas& icons = windows_.Icons();
    UiRenderer& renderer = windows_.Renderer();
    PaintList list(allocator_);
    entry.window->App().PreparePaintList(list);
    list.SetVectorImageResolver(&icons);
    auto result = entry.area->PaintFloatingPreview(list);
    if (!result) {
        return result;
    }

    DrawBatch batch(allocator_);
    result = batch.Build(list);
    if (!result) {
        return result;
    }

    // 미리보기는 오프스크린 렌더 타깃에 그려 읽는다(창 pass는 스왑 체인이라 다시 읽을 수 없다 —
    // 18.8절). 처음 창 밖으로 나온 한 번만 그리므로 그 자리에서 읽기를 기다린다.
    const uint32 width = static_cast<uint32>(size.Value().x);
    const uint32 height = static_cast<uint32>(size.Value().y);
    auto target = renderer.CreateRenderTarget(width, height, UiTextureSampling::Image);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    // 창 그리기가 쓰는 공용 버퍼와 섞이지 않게 지역 버퍼로 미리보기만 그린다.
    UiDrawBuffer buffer(allocator_);
    result = buffer.AddOffscreen(target.Value(), width, height, PreviewClear, batch);
    // 미리보기가 받은 SVG 자리의 페이지와 글리프를 그리기 전에 올린다(17.2절 프레임 순서).
    if (result) {
        result = windows_.UploadPaintResources();
    }

    if (result) {
        result = renderer.DrawWindows(buffer);
    }

    if (!result) {
        return result;
    }

    auto capture = renderer.RequestCapture(target.Value());
    if (!capture) {
        return Result<void>::Failure(capture.Error());
    }

    Array<uint8> pixels(allocator_);
    result = renderer.WaitCapture(capture.Value());
    if (result) {
        result = renderer.TakeCapture(capture.Value(), pixels);
    }

    if (!result) {
        return result;
    }

    auto image = platform::DragImage::Create(allocator_, window, position.Value(), size.Value(),
                                             pixels.View(), PreviewAlpha);
    if (!image) {
        return Result<void>::Failure(image.Error());
    }

    entry.dragImage = Move(image.Value());
    entry.previewPosition = position.Value();
    return Result<void>::Success();
}

void DockWindowController::OnWindowFrame(UiWindow& window, bool visible) noexcept {
    Entry* entry = Find(window);
    if (entry == nullptr) {
        return;
    }

    if (!visible) {
        ResetDragImage(*entry);
        return;
    }

    // 미리보기 표시에 실패해도 원래 탭과 드롭 처리는 유지한다. 같은 끌기 동안 다시 시도하도록
    // 제스처 기록을 되돌린다.
    if (auto previewed = UpdateDragImage(*entry); !previewed) {
        ResetDragImage(*entry);
        Log::Warning(LogToolElements, "The floating tab preview could not be drawn: {Error}",
                     ErrorCodeName(previewed.Error()));
    }
}

void DockWindowController::OnStepBegin() noexcept {
    // 되살린 창들은 집 창이 화면에 나온 뒤에 연다(33.25절 4). 모달이 떠 있으면 물음을 가리지 않게
    // 닫힐 때까지 기다린다. 창을 여는 동안 항목이 바뀌므로 자리 index로 걷는다.
    for (usize index = 0; index < entries_.Size() && windows_.ActiveModalWindow() == nullptr;
         ++index) {
        Entry& entry = *entries_[index];
        const platform::Window& window = entry.window->NativeWindow();
        const bool ready =
            windows_.AreWindowsHidden() || (window.IsShown() && !window.IsMinimized());
        if (entry.IsHome() && ready && !window.IsCloseRequested()) {
            OpenRestoredWindows(entry);
        }
    }
}

bool DockWindowController::ShouldCloseWindow(UiWindow& window) noexcept {
    // 탭이 모두 빠진 떠 있는 창은 닫는다. 집 창은 비어도 남는다.
    const Entry* entry = Find(window);
    return entry != nullptr && !entry->IsHome() && entry->area->ActiveChildren().IsEmpty();
}

Result<void> DockWindowController::ReturnTabs(Entry& entry) noexcept {
    if (entry.IsHome()) {
        return Result<void>::Success();
    }

    while (entry.area->RegisteredCount()) {
        const auto info = entry.area->TabInfo(0);
        if (!info) {
            return Result<void>::Failure(info.Error());
        }

        if (auto moved = entry.area->TransferTabTo(info.Value().id, *entry.home->area); !moved) {
            return moved;
        }
    }

    return Result<void>::Success();
}

Result<void> DockWindowController::OnWindowClosing(UiWindow& window, bool closeRequested) noexcept {
    // 집 창은 아직 닫기를 거절할 수 있다(다른 listener의 물음). 떠난 창은 집 창이 실제로 빠질 때나
    // 집 창의 주인이 CloseFloatingWindows를 부를 때 닫는다.
    Entry* entry = Find(window);
    if (entry == nullptr || entry->IsHome()) {
        return Result<void>::Success();
    }

    // 끝내기는 모든 창에 닫기를 요청한다. 주 창의 물음이 끝내기를 거둘 수 있으므로 떠난 창은 남겨
    // 두고, 정말 끝나면 Run이 다시 묻는다.
    const UiWindow* const primary = windows_.Primary();
    if (closeRequested && primary != nullptr && primary->NativeWindow().IsCloseRequested()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 치던 값을 확정한다(닫기 단추와 Alt+F4는 초점을 옮기지 않는다). 확정이 창을 바꿨을 수 있다.
    (void)window.App().SetFocus(0, {});
    entry = Find(window);
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    // 창의 자리와 배치를 기록한다(33.25절). 사용자가 닫은 창은 탭을 닫은 채, Run 끝의 창은 다음
    // 실행에 그대로 열리게 지금 모습으로 적는다.
    if (closeRequested) {
        entry->area->CloseTabsInPlace();
    }

    if (auto recorded = RecordWindow(*entry); !recorded) {
        Log::Warning(LogToolElements,
                     "The place of a closed floating window could not be kept ({Error}); its tabs "
                     "open in a new window next time",
                     ErrorCodeName(recorded.Error()));
    }

    // 그 창의 탭을 닫고 등록은 집으로 되돌린다(Docs/Design/UiToolkit 33.19절 — 열린 채 집 영역에
    // 붙이면 종료 저장 배치에 떠 있던 패널이 집 창 자리로 들어간다).
    entry->area->CloseWindowTabs();
    return ReturnTabs(*entry);
}

void DockWindowController::OnWindowRemoved(UiWindow& window) noexcept {
    Entry* entry = Find(window);
    if (entry == nullptr) {
        return;
    }

    if (entry->IsHome()) {
        DetachHome(*entry);
        return;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].Get() == entry) {
            RemoveEntry(index);
            return;
        }
    }
}

} // namespace rocks::ui
