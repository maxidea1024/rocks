#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>

namespace rocks::ui {

class NotificationItem;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class WorldDocument;

// 레벨 문서가 명령을 거부하면 까닭을 셸 알림으로 보인다(DocumentListener::OnEditRefused). 명령마다
// 글을 띄우지 않고 여기서만 띄운다. 앞의 알림이 아직 보이면 새로 쌓지 않고 사라질 때를 미룬다.
//
// 예(셸 RunWindows):
//   ShellEditRefusalNotice refusals(allocator, levels.Session(), notifications);
//   if (auto started = refusals.Start(); !started) { ... }
//
// 수명: levels와 notifications는 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellEditRefusalNotice final : private EditorLevelSessionListener, private DocumentListener {
public:
    ShellEditRefusalNotice(Allocator& allocator, EditorLevelSession& levels,
                           EditorNotifications& notifications) noexcept;
    ~ShellEditRefusalNotice();

    ShellEditRefusalNotice(const ShellEditRefusalNotice&) = delete;
    ShellEditRefusalNotice& operator=(const ShellEditRefusalNotice&) = delete;

    // 레벨 세션을 듣는다. 레벨이 이미 열려 있으면 그 문서도 듣는다. 한 번만 부른다. 오류:
    // AddListener의 오류(할당 실패).
    Result<void> Start() noexcept;

private:
    void OnLevelChanged(EditorLevelSession& session) noexcept override;
    void OnLevelClosing(EditorLevelSession& session) noexcept override;
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    void OnEditRefused(const EditDocument& document, CommandIssue issue) noexcept override;

    // 지금 열린 레벨의 문서로 옮겨 듣는다.
    Result<void> Follow() noexcept;
    void Leave() noexcept;

    Allocator& allocator_;
    EditorLevelSession& levels_;
    EditorNotifications& notifications_;
    WorldDocument* document_ = nullptr;
    WeakPtr<ui::NotificationItem> shown_;
    bool listening_ = false;
};

} // namespace rocks::editor
