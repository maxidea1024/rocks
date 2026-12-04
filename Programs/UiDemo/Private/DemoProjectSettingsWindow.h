#pragma once

#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

namespace rocks::ui {

namespace gallery {

class GalleryWindow;
}

// UiDemo 프로젝트 설정 창이다(Docs/Design/UiToolkit 33.13절 — 독 연결 없는 독립 창). 열려 있으면
// Open이 그 창을 앞으로 가져오고, 없으면 갤러리의 설정 독 영역을 만들어 새 OS 창으로 연다. 창이
// 닫히면 OnWindowRemoved로 잊는다. OS 파일 드래그 처리기는 IsSettingsWindow로 이 창을 거른다.
//
// 수명: windows·gallery보다 늦게 만들고 먼저 부순다(소멸자가 listener를 뗀다).
class DemoProjectSettingsWindow final : public UiWindowSetListener {
public:
    DemoProjectSettingsWindow(Allocator& allocator, UiWindowSet& windows,
                              gallery::GalleryWindow& gallery) noexcept;
    ~DemoProjectSettingsWindow() noexcept override;
    DemoProjectSettingsWindow(const DemoProjectSettingsWindow&) = delete;
    DemoProjectSettingsWindow& operator=(const DemoProjectSettingsWindow&) = delete;

    // 창을 연다(이미 있으면 앞으로). 오류: listener 등록·설정 내용·OS 창·창 표면을 만들지 못한
    // 원인.
    Result<void> Open() noexcept;
    // window가 이 설정 창인가(OS 파일 끌기 처리기가 이 창을 거른다 — 설정 창은 파일을 받지 않는다).
    bool IsSettingsWindow(const UiWindow& window) const noexcept;

    void OnWindowRemoved(UiWindow& window) noexcept override;

private:
    Allocator& allocator_;
    UiWindowSet& windows_;
    gallery::GalleryWindow& gallery_;
    UiWindow* window_ = nullptr;
    bool listening_ = false;
};

} // namespace rocks::ui
