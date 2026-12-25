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

} // namespace

DockWindowController::DockWindowController(Allocator& allocator, UiWindowSet& windows) noexcept
    : allocator_(allocator), windows_(windows), entries_(allocator) {
}

DockWindowController::~DockWindowController() noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        entry->area->SetOnExternalDrop({});
        entry->area->SetWindowHitTest({});
    }

    if (listening_) {
        windows_.RemoveListener(*this);
    }
}

Result<void> DockWindowController::Attach(UiWindow& window,
                                          const SharedPtr<DockManager>& area) noexcept {
    if (!listening_) {
        if (auto added = windows_.AddListener(*this); !added) {
            return added;
        }

        listening_ = true;
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Entry* entry = made.Value().Get();
    entry->window = &window;
    entry->area = area;
    if (auto stored = entries_.TryPushBack(Move(made.Value())); !stored) {
        return stored;
    }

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

DockWindowController::Entry* DockWindowController::Find(UiWindow& window) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->window == &window) {
            return entry.Get();
        }
    }

    return nullptr;
}

SharedPtr<DockManager> DockWindowController::FindArea(Entry& source, Vec2 point,
                                                      Vec2& clientPoint) noexcept {
    auto desktop = DesktopPoint(source.window->NativeWindow(), point);
    if (!desktop) {
        return {};
    }

    for (const UniquePtr<Entry>& other : entries_) {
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
        if (other->area->GetGeometry().Contains(position)) {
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

Result<void> DockWindowController::OpenTabInNewWindow(UiWindow& owner, StringView id,
                                                      Vec2 size) noexcept {
    Entry* source = Find(owner);
    if (source == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 이름 없이 등록한 탭도 있어 등록 여부는 목록으로 본다.
    bool registered = false;
    for (usize at = 0; !registered && at < source->area->RegisteredCount(); ++at) {
        auto info = source->area->TabInfo(at);
        registered = info && info.Value().id == id;
    }

    if (!registered) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (source->area->IsOpen(id)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!math::IsFinite(size.x) || !math::IsFinite(size.y) || size.x <= 0 || size.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return OpenTabWindow(*source, id, {.size = size, .centered = true});
}

Result<bool> DockWindowController::RevealTab(StringView id) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (!entry->area->IsOpen(id)) {
            continue;
        }

        if (auto activated = entry->area->ActivateTab(id); !activated) {
            return Result<bool>::Failure(activated.Error());
        }

        if (!windows_.AreWindowsHidden()) {
            entry->window->NativeWindow().ShowAndActivate();
        }

        return Result<bool>::Success(true);
    }

    return Result<bool>::Success(false);
}

Result<bool> DockWindowController::DrawAttention(StringView id) noexcept {
    auto revealed = RevealTab(id);
    if (!revealed || !revealed.Value()) {
        return revealed;
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->area->FlashTab(id)) {
            break;
        }
    }

    return revealed;
}

bool DockWindowController::IsTabOpen(StringView id) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->area->IsOpen(id)) {
            return true;
        }
    }

    return false;
}

Result<bool> DockWindowController::CloseTab(StringView id) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (!entry->area->IsOpen(id)) {
            continue;
        }

        if (auto closed = entry->area->CloseTab(id); !closed) {
            return Result<bool>::Failure(closed.Error());
        }

        return Result<bool>::Success(true);
    }

    return Result<bool>::Success(false);
}

Result<void> DockWindowController::OpenTabWindow(Entry& source, StringView id,
                                                 const TabWindowPlacement& placement) noexcept {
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
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 제목 높이를 재지 못하면 제목 없는 막대 높이로 연다(메모리 부족만 실패).
    float titleHeight = 0;
    auto label = windows_.MakeTitle(title, frameStyle.title.font);
    if (!label) {
        if (label.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(label.Error());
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
        return Result<void>::Failure(shown.Error());
    }

    desc.title = shownTitle.IsEmpty() ? id : shownTitle.View();
    // 크기는 논리 크기(창이 놓인 모니터의 DPI로 키운다), desktopPosition은 물리 픽셀이다(19.2절).
    // 테두리·제목 막대도 논리 크기다.
    const float scale = sourceWindow.DpiScale();
    Vec2 content = placement.size;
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
            return Result<void>::Failure(origin.Error());
        }

        const Vec2 area{static_cast<float>(work.Value().max.x - work.Value().min.x) / scale,
                        static_cast<float>(work.Value().max.y - work.Value().min.y) / scale};
        const Vec2 frame{inset.x + inset.z, inset.y + inset.w + barHeight};
        content.x = math::Min(content.x, math::Max(area.x - frame.x, 1.0f));
        content.y = math::Min(content.y, math::Max(area.y - frame.y, 1.0f));
        const Vec2 offset{(area.x - content.x - frame.x) * 0.5f,
                          (area.y - content.y - frame.y) * 0.5f};
        // desktop은 독 영역 내용 왼쪽 위다(아래 창 위치 셈과 같은 기준).
        desktop = {origin.Value().x + static_cast<int32>((offset.x + inset.x) * scale),
                   origin.Value().y + static_cast<int32>((offset.y + inset.y + barHeight) * scale)};
    }

    desc.width = static_cast<uint32>(content.x + inset.x + inset.z);
    desc.height = static_cast<uint32>(content.y + inset.y + inset.w + barHeight);
    desc.positionClientOrigin = true;
    desc.useDesktopPosition = true;
    desc.desktopPosition = {desktop.x - static_cast<int32>(inset.x * scale),
                            desktop.y - static_cast<int32>((inset.y + barHeight) * scale)};
    desc.frame = platform::WindowFrame::Custom;
    desc.visible = !windows_.AreWindowsHidden();
    desc.icons = windows_.WindowIcons();
    // 떠 있는 탭 창은 주 창이 OS owner다(UE Nomad 탭 창은 루트 창 native child — 주 창 위에 있고
    // 작업 표시줄 단추가 없다, 33.19절). 주 창은 모든 떠 있는 창보다 오래 산다.
    if (UiWindow* primary = windows_.Primary(); primary != nullptr) {
        desc.owner = &primary->NativeWindow();
    }

    auto window = platform::Window::Create(allocator_, desc);
    // 직접 그린 테두리를 지원하지 않는 플랫폼은 OS 테두리로 연다.
    if (!window && window.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        desc.width = static_cast<uint32>(content.x);
        desc.height = static_cast<uint32>(content.y);
        desc.desktopPosition = desktop;
        window = platform::Window::Create(allocator_, desc);
    }

    if (!window) {
        return Result<void>::Failure(window.Error());
    }

    auto area = SharedPtr<DockManager>::TryMake(allocator_, allocator_);
    if (!area) {
        return Result<void>::Failure(area.Error());
    }

    // 떼어 낸 창의 탭 머리도 같은 셰이퍼로 툴팁을 단다.
    area.Value()->SetTextShaper(source.area->GetTextShaper());
    // 떠 있는 창의 왼쪽 위 탭 줄은 창을 끄는 손잡이라 숨기지 못한다(33.20절).
    area.Value()->SetFloatingWindow(true);

    auto added = windows_.Add(Move(window.Value()), area.Value(), title);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    // 닫힌 탭(새 창 열기)은 닫힌 채 옮겨 새 창에서 연다.
    const bool wasOpen = source.area->IsOpen(id);
    auto attached = Attach(*added.Value(), area.Value());
    if (attached) {
        attached = source.area->TransferTabTo(id, *area.Value());
    }

    if (attached && !wasOpen) {
        attached = area.Value()->OpenTab(id);
        // 열지 못한 탭은 원래 영역으로 돌린다(닫힌 채).
        if (!attached) {
            (void)area.Value()->TransferTabTo(id, *source.area);
        }
    }

    // 아직 그리지 않은 창이므로 바로 뺀다(OnWindowRemoved가 항목을 지운다).
    if (!attached) {
        windows_.Remove(*added.Value());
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

bool DockWindowController::ShouldCloseWindow(UiWindow& window) noexcept {
    // 탭이 모두 빠진 떠 있는 창은 닫는다.
    Entry* entry = Find(window);
    return entry != nullptr && entry->area->ActiveChildren().IsEmpty();
}

Result<void> DockWindowController::ReturnTabs(Entry& entry) noexcept {
    // 탭은 집합의 주 창 독 영역으로 되돌린다(Attach 순서와 무관).
    DockManager* primary = nullptr;
    for (const UniquePtr<Entry>& candidate : entries_) {
        if (candidate->window->IsPrimary()) {
            primary = candidate->area.Get();
        }
    }

    if (primary == nullptr || entry.window->IsPrimary()) {
        return Result<void>::Success();
    }

    while (entry.area->RegisteredCount()) {
        const auto info = entry.area->TabInfo(0);
        if (!info) {
            return Result<void>::Failure(info.Error());
        }

        auto moved = entry.area->TransferTabTo(info.Value().id, *primary);
        if (!moved) {
            return moved;
        }
    }

    return Result<void>::Success();
}

Result<void> DockWindowController::OnWindowClosing(UiWindow& window, bool) noexcept {
    Entry* entry = Find(window);
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    // OS 닫기든 Run 끝이든 그 창의 탭을 닫고 등록은 주 창으로 되돌린다(Docs/Design/UiToolkit
    // 33.19절 — 열린 채 주 창에 붙이면 종료 저장 배치에 떠 있던 패널이 주 창 자리로 들어간다).
    entry->area->CloseWindowTabs();
    return ReturnTabs(*entry);
}

void DockWindowController::OnWindowRemoved(UiWindow& window) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index]->window != &window) {
            continue;
        }

        entries_[index]->area->SetOnExternalDrop({});
        entries_[index]->area->SetWindowHitTest({});
        (void)entries_.TryRemoveAt(index, 1);
        return;
    }
}

} // namespace rocks::ui
