#pragma once

#include "LevelScriptWaitTask.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Shell/SparksProgramChange.h>
#include <EditorFramework/Shell/SparksProject.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class NotificationItem;
enum class NotificationCompletionState : uint8;

} // namespace rocks::ui

namespace rocks::editor {

// 저장한 원문이 컴파일되기를 기다렸다가 열린 레벨에 할 일(LevelScriptWaitTask)을 한다
// (Docs/Design/LevelScript 11.10절 "열기 명령"). 기다리는 동안 알림을 띄우고, 할 수 없는 까닭을
// 알림에 적은 채 계속 기다린다. 한 번에 하나만 기다린다. UI 스레드 전용이다.
//
// 끝나는 때: 일을 끝냄, 사용자가 Cancel을 누름, 레벨을 닫거나 다른 레벨을 엶, 할 까닭이 없어짐
// (LevelScriptWaitTask::IsObsolete), End. 레벨을 다시 열어야 적용되는 프로그램
// (SparksProgramChange::Blocked)이면 다른 레벨을 여는 동안에도 남고, 그 레벨로 돌아오면 다시 해
// 본다.
//
// 사용 예:
//   auto started = wait_.Start(context, Move(task), plan.file.View());
//   ... 셸 프레임마다 wait_.Update(), 셸에서 떨어지기 전에 wait_.End() ...
class LevelScriptWait final {
public:
    explicit LevelScriptWait(Allocator& allocator) noexcept;
    ~LevelScriptWait() noexcept;

    LevelScriptWait(const LevelScriptWait&) = delete;
    LevelScriptWait& operator=(const LevelScriptWait&) = delete;

    // 열린 레벨에 task를 한다. 지금 할 수 있으면 바로 하고 끝난다. 아니면 기다린다. file은
    // 기다리는 원문 파일이다. 앞서 기다리던 것은 끝낸다. context가 가리키는 것은 End까지 산다.
    // 오류: task, levels, sparks가 없거나 열린 레벨이 없음 InvalidArgument, 할당 실패.
    Result<void> Start(const LevelEditorMenuContext& context, UniquePtr<LevelScriptWaitTask> task,
                       StringView file) noexcept;

    // 셸 프레임마다 부른다. 레벨이 바뀌었거나 할 까닭이 없어졌으면 끝내고, 저장 컴파일의 상태를
    // 알림에 옮기고, 미뤄 둔 일을 다시 해 본다.
    void Update() noexcept;

    // 미뤄 둔 일이 있어 다음 프레임이 바로 필요한지다.
    bool NeedsFrames() const noexcept;

    // 기다리기를 끝내고 알림을 지운다. 파일은 그대로다. 기다리지 않으면 아무것도 하지 않는다.
    void End() noexcept;

    bool IsWaiting() const noexcept {
        return waiting_;
    }

    // level에 할 일을 기다리는지다.
    bool IsWaitingFor(AssetId level) const noexcept {
        return waiting_ && level_ == level;
    }

    // 기다리는 원문 파일이다(기다리지 않으면 비어 있다).
    StringView File() const noexcept {
        return file_.View();
    }

    // 떠 있는 알림이다(시험 — 없으면 null).
    SharedPtr<ui::NotificationItem> Notice() const noexcept {
        return notice_.Lock();
    }

private:
    void HandleProgramChanged(SparksProgramChange change) noexcept;
    bool IsLevelOpen() const noexcept;
    // 기다리던 레벨이 닫혔다. 막혀 있으면 남고 아니면 끝낸다.
    void LeaveLevel() noexcept;
    // Tryout 중이거나 사용자가 무언가를 끌고 있어 지금 레벨을 바꿀 수 없는지다.
    bool IsBusy() const noexcept;
    // 할 수 있으면 한다. 지금 바꿀 수 없으면 다음 프레임으로 미룬다.
    void TryTask() noexcept;
    void ShowNotice() noexcept;
    // 아직 하지 못한 까닭이다. 없으면 파일 경로다.
    Text Reason() const noexcept;
    void ShowReason() noexcept;
    // 알림을 결과의 글로 바꾸고 사라지게 한다. 떠 있는 알림이 없으면 아무것도 하지 않는다.
    void FinishNotice(Text title, Text reason, ui::NotificationCompletionState state) noexcept;
    void Release() noexcept;

    Allocator& allocator_;
    LevelEditorMenuContext context_{};
    AssetId level_{};
    UniquePtr<LevelScriptWaitTask> task_;
    String file_;
    WeakPtr<ui::NotificationItem> notice_;
    DelegateHandle changed_{};
    // 컴파일된 프로그램으로도 하지 못한 까닭이다. 다음 프로그램이 적용되면 지운다.
    Text problem_;
    // 마지막으로 받은 알림과 마지막으로 본 상태다.
    SparksProgramChange change_ = SparksProgramChange::Applied;
    SparksCompileState compile_ = SparksCompileState::Ready;
    bool waiting_ = false;
    bool retry_ = false;
    // 막힌 채로 다른 레벨을 열었다. 돌아오면 다시 해 본다.
    bool away_ = false;
};

} // namespace rocks::editor
