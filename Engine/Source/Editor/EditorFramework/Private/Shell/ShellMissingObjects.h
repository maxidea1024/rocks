#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <Localization/Text.h>

namespace rocks::ui {

class CustomDialog;
class Element;
class NotificationItem;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class ShellMissingPlugins;

// 뺀 객체를 버릴지 묻는 창의 단추 번호다(CustomDialog 결과·단추 순서).
enum class MissingObjectsButton : uint8 {
    Remove,
    Cancel
};

// 등록되지 않은 타입의 객체를 빼고 연 레벨을 다시 저장할 길이다(Docs/Design/BuildTargets 3.15절
// BD65). 그런 레벨이 열리면 "Remove Missing Objects..." 단추가 있는 알림을 띄우고, 누르면 뺀 수와
// 플러그인을 보이며 묻는다. 받아들이면 레벨의 읽기 전용을 풀고 dirty로 둔다. 저장은 사용자가 한다.
// 읽기 전용의 다른 까닭이 있으면(EditorLevelSession::CanRemoveSkippedObjects가 거짓) 띄우지 않는다.
// 알림과 물음은 레벨을 닫으면 사라진다.
//
// 사용 예(셸):
//   ShellMissingObjects missingObjects(allocator, levels.Session(), missingPlugins, notifications,
//                                      shaper);
//   if (auto started = missingObjects.Start(); !started) { ... 알림 없이 계속한다 ... }
//   missingObjects.AttachWindow(root);
//   ...
//   missingObjects.DetachWindow();
//
// 수명: 생성자가 받은 것은 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellMissingObjects final : private EditorLevelSessionListener {
public:
    ShellMissingObjects(Allocator& allocator, EditorLevelSession& session,
                        ShellMissingPlugins& plugins, EditorNotifications& notifications,
                        SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ShellMissingObjects() noexcept;

    ShellMissingObjects(const ShellMissingObjects&) = delete;
    ShellMissingObjects& operator=(const ShellMissingObjects&) = delete;

    // 레벨이 열리고 닫히는 것을 듣기 시작한다. 오류: 할당 실패, 두 번 부름 InvalidArgument.
    Result<void> Start() noexcept;

    // 물음을 띄울 창의 부품이다.
    void AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept;
    // 물음을 닫고 창을 잊는다(창 집합이 부서지기 전에 부른다).
    void DetachWindow() noexcept;

    // 뺀 객체를 버릴지 묻는다(알림의 단추). 오류: 이미 묻는 중 AlreadyExists, 버릴 수 없는
    // 레벨이거나 창이 없음 NotReady, 할당 실패, 창 열기의 오류.
    Result<void> Ask() noexcept;

    // 열린 물음과 떠 있는 알림이다(없으면 null — 시험·self-test).
    ui::CustomDialog* Dialog() const noexcept;
    SharedPtr<ui::NotificationItem> Notice() const noexcept;

private:
    void OnLevelChanged(EditorLevelSession& session) noexcept override;
    void OnLevelClosing(EditorLevelSession& session) noexcept override;

    void ShowNotice() noexcept;
    void HideNotice() noexcept;
    void CloseQuestion() noexcept;
    void HandleClosed(int32 result) noexcept;
    // 버리지 못했음을 알린다.
    void ReportFailure(ErrorCode error) noexcept;
    // 열린 레벨의 짧은 이름이다.
    Result<void> LevelName(String& out) const noexcept;
    // 뺀 객체와 값을 읽지 못한 컴포넌트를 더한 수다.
    uint64 MissingCount() const noexcept;
    Result<SharedPtr<ui::Element>> BuildContent() const noexcept;
    Result<void> AddParagraph(ui::VerticalStack& column, const Text& text,
                              float before) const noexcept;

    Allocator& allocator_;
    EditorLevelSession& session_;
    ShellMissingPlugins& plugins_;
    EditorNotifications& notifications_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Element> anchor_;
    SharedPtr<ui::CustomDialog> prompt_;
    WeakPtr<ui::NotificationItem> notice_;
    bool started_ = false;
};

} // namespace rocks::editor
