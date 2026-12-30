#include "DemoProjectSettingsWindow.h"

#include "Gallery/GalleryWindow.h"

namespace rocks::ui {

namespace {

// 프로젝트 설정 창 크기다(UE Project Settings 창처럼 가운데에 연다). 제목은
// GalleryWindow::ProjectSettingsTab이다.
constexpr uint32 ProjectSettingsWidth = 1100;
constexpr uint32 ProjectSettingsHeight = 760;

} // namespace

DemoProjectSettingsWindow::DemoProjectSettingsWindow(Allocator& allocator, UiWindowSet& windows,
                                                     gallery::GalleryWindow& gallery) noexcept
    : allocator_(allocator), windows_(windows), gallery_(gallery) {
}

DemoProjectSettingsWindow::~DemoProjectSettingsWindow() noexcept {
    if (listening_) {
        windows_.RemoveListener(*this);
    }
}

Result<void> DemoProjectSettingsWindow::Open() noexcept {
    if (window_) {
        window_->NativeWindow().ShowAndActivate();
        return Result<void>::Success();
    }

    if (!listening_) {
        auto added = windows_.AddListener(*this);
        if (!added) {
            return added;
        }

        listening_ = true;
    }

    auto content = gallery_.CreateProjectSettings();
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    platform::WindowDesc desc;
    desc.title = gallery::GalleryWindow::ProjectSettingsTab;
    desc.width = ProjectSettingsWidth;
    desc.height = ProjectSettingsHeight;
    desc.centerInWorkArea = true;
    desc.frame = platform::WindowFrame::Custom;
    desc.icons = windows_.WindowIcons();
    auto native = platform::Window::Create(allocator_, desc);
    // 직접 그린 테두리를 지원하지 않는 플랫폼은 OS 테두리로 연다.
    if (!native && native.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        native = platform::Window::Create(allocator_, desc);
    }

    if (!native) {
        return Result<void>::Failure(native.Error());
    }

    // 독 연결 없이 더한다 — 탭 띄우기·창 사이 탭 끌기 대상이 아니다(33.13절). 제목은 탭 id다(임시
    // FromValue — LZ2d 검토 목록).
    const Text title = Text::FromValue(gallery::GalleryWindow::ProjectSettingsTab);
    if (!title.IsValid()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto added = windows_.Add(Move(native.Value()), content.Value(), title);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    window_ = added.Value();
    window_->NativeWindow().ShowAndActivate();
    return Result<void>::Success();
}

bool DemoProjectSettingsWindow::IsSettingsWindow(const UiWindow& window) const noexcept {
    return &window == window_;
}

void DemoProjectSettingsWindow::OnWindowRemoved(UiWindow& window) noexcept {
    if (&window == window_) {
        window_ = nullptr;
    }
}

} // namespace rocks::ui
