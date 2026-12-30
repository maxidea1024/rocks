#pragma once

#include <Core/Containers/Array.h>
#include <ToolElements/Colors/ColorThemeStore.h>

namespace rocks::ui {

// UiDemo 색 테마 파일이다(Docs/Design/UiToolkit 25.7절 — Saved/UiDemo/ColorThemes.json). 시작 때
// 읽고, EnableSaving 뒤로는 저장소가 바뀔 때마다 원자적으로 쓴다. 읽은 파일이 손상이었으면 첫 저장
// 전에 원본을 ColorThemes.corrupt.json으로 남긴다(남기지 못하면 저장하지 않는다 — 사용자 파일을
// 조용히 덮어쓰지 않는다). 있던 파일을 읽지 못했으면(크기 초과·공유 위반·권한) 저장하지 않는다.
// 자체 시험·캡처는 저장을 켜지 않는다(사용자 파일을 바꾸지 않는다).
//
// 갤러리(테마 막대들)보다 오래 살아야 한다.
class DemoColorThemes {
public:
    explicit DemoColorThemes(Allocator& allocator) noexcept;
    ~DemoColorThemes() noexcept;
    DemoColorThemes(const DemoColorThemes&) = delete;
    DemoColorThemes& operator=(const DemoColorThemes&) = delete;

    ColorThemeStore& Store() noexcept;
    // 파일을 읽는다. 없으면 기본 상태, 읽기 실패·손상은 경고 로그와 기본 상태다.
    void Load() noexcept;
    // 바뀔 때마다 저장한다. 구독 실패(할당)는 그 오류다.
    Result<void> EnableSaving() noexcept;

private:
    void Save() noexcept;

    Allocator& allocator_;
    ColorThemeStore store_;
    // 손상 파일의 원본 바이트다(첫 저장 전에 남긴다).
    Array<uint8> original_;
    DelegateHandle subscription_{};
    bool saving_ = false;
    // 시작 때 있던 파일을 읽지 못했다(덮어쓰지 않게 저장을 막는다)·그 까닭을 한 번 남겼다.
    bool unreadable_ = false;
    bool unreadableReported_ = false;
};

} // namespace rocks::ui
