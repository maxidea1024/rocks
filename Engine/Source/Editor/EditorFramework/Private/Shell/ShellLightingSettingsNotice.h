#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks {

class Allocator;

namespace ui {

class Element;
class MessageDialog;
class TextShaper;

} // namespace ui

} // namespace rocks

namespace rocks::editor {

class EditorLevelSession;

// 구운 조명을 지우는 레벨 설정을 켜면 다음 굽기에야 적용된다고 알린다(Docs/Design/Ignis 14.16.7절 —
// UE AWorldSettings::PostEditChangeProperty의 bForceNoPrecomputedLighting 안내).
//
// 예(셸 RunWindows):
//   ShellLightingSettingsNotice notice(allocator, levels.Session(), shaper);
//   notice.AttachWindow(content.root);
//   ... 프레임 갱신마다 notice.Tick(); ...
//   notice.DetachWindow();
//
// 수명: levels는 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellLightingSettingsNotice {
public:
    ShellLightingSettingsNotice(Allocator& allocator, EditorLevelSession& levels,
                                SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ShellLightingSettingsNotice();

    ShellLightingSettingsNotice(const ShellLightingSettingsNotice&) = delete;
    ShellLightingSettingsNotice& operator=(const ShellLightingSettingsNotice&) = delete;

    // 안내를 띄울 주 창 안의 부품이다.
    void AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept;
    void DetachWindow() noexcept;

    // 문서가 바뀌었으면 설정을 앞의 값과 견준다. 레벨을 연 때의 값이 기준이다.
    void Tick() noexcept;

    // 지금까지 안내한 수다(시험).
    uint32 NoticeCount() const noexcept {
        return notices_;
    }

private:
    struct Flags {
        bool noPrecomputedLighting = false;
        bool volumeLightmapsOnly = false;
    };

    Flags ReadFlags() const noexcept;
    void Show() noexcept;

    Allocator& allocator_;
    EditorLevelSession& levels_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Element> anchor_;
    SharedPtr<ui::MessageDialog> dialog_;
    Flags seen_;
    uint64 generation_ = 0;
    uint64 revision_ = 0;
    uint32 notices_ = 0;
};

} // namespace rocks::editor
