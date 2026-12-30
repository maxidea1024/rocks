#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::ui {
class CustomDialog;
class Element;
class MenuBuilder;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class ShellSparksSave;

// Message Log `Sparks` listing의 Retire ID 흐름이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md
// 32.127절 d4-D1·d4-D2). 행 메뉴에 `Retire ID` 항목을 달고, 누르면 확인 대화상자(`Retire`·
// `Cancel`)를 거쳐 저장 compile에 은퇴를 건다(ShellSparksSave::RequestRetire). 결과 알림은 저장
// compile의 몫이다(d4-D4).
//
// 사용 예(셸):
//   ShellSparksRetire retire(allocator, shaper, sparksSave, notifications);
//   ShellSparksMessageLog listing(sparksSave.Diagnostics(), &retire);
//   retire.AttachWindow(content.root);   // 창 집합이 부서지기 전에 DetachWindow
//
// 수명: 저장 compile·알림 서비스보다 먼저 부서지고, listing보다 오래 산다. UI 스레드 전용이다.
class ShellSparksRetire final {
public:
    ShellSparksRetire(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, ShellSparksSave& save,
                      EditorNotifications& notifications) noexcept;
    // 열린 물음을 닫는다(답 없이 — 은퇴하지 않는다).
    ~ShellSparksRetire() noexcept;

    ShellSparksRetire(const ShellSparksRetire&) = delete;
    ShellSparksRetire& operator=(const ShellSparksRetire&) = delete;

    // 확인 대화상자를 띄울 부품(주 창 트리 안)이다. 창 집합이 부서지기 전에 DetachWindow를 부른다.
    void AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept;
    // 열린 물음을 닫고 부품을 뗀다.
    void DetachWindow() noexcept;

    // count개 항목을 지금 은퇴할 수 없는 까닭이다(할 수 있으면 빈 Text — d4-D1 툴팁): 상한을
    // 넘음, 저장 compile 꺼짐, 은퇴가 대기·도는 중 순으로 본다.
    Text BlockedReason(usize count) const noexcept;

    // 행 메뉴에 `Retire ID`를 단다(d4-D1). selected는 고른 진단 index(저장 compile 진단 목록의
    // index)다. 은퇴 항목이 있는 진단이 없으면 달지 않는다. 항목 글과 목록 Version을 복사해 두고,
    // 누를 때 Version이 다르면 Info 한 줄 뒤 아무것도 하지 않는다(d3 재리뷰 N1).
    void AddMenuEntry(ui::MenuBuilder& menu, Span<const usize> selected) noexcept;

    // 은퇴 항목(`<kind>:<manifest 키>`)을 확인 대화상자로 묻는다(d4-D2). 창이 없으면 Error, 물음이
    // 이미 열렸으면 Info 한 줄 뒤 버리고, 빈 목록은 아무것도 하지 않는다. Retire면
    // RequestRetire이고, 거절되면 Warning과 실패 알림(Show Log)이다.
    void Confirm(Span<const StringView> entries) noexcept;

    // 물음이 열렸는지와 그 대화상자·본문이다(self-test·시험 — 닫혀 있으면 null).
    bool IsPrompting() const noexcept;
    ui::CustomDialog* Prompt() const noexcept {
        return prompt_.Get();
    }

    const Text& PromptMessage() const noexcept {
        return message_;
    }

    // 지난 메뉴에 단 항목 수다(중복을 뺀 수 — 시험).
    usize MenuEntryCount() const noexcept {
        return menuEntries_.Size();
    }

private:
    void ConfirmMenuEntries() noexcept;
    void HandleClosed(int32 result) noexcept;
    void NotifyRefused(Text&& reason) noexcept;
    Result<void> CopyEntries(Span<const StringView> entries, Array<String>& out) noexcept;
    Result<void> MakeMessage(Text& out) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ShellSparksSave& save_;
    EditorNotifications& notifications_;
    SharedPtr<ui::Element> anchor_;
    SharedPtr<ui::CustomDialog> prompt_;
    Text message_{};
    // 물음 중인 항목이다.
    Array<String> entries_;
    // 마지막 메뉴의 항목과 그때의 진단 목록 Version이다.
    Array<String> menuEntries_;
    uint64 menuVersion_ = 0;
};

} // namespace rocks::editor
