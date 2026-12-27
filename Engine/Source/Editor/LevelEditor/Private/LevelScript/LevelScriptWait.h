#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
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

} // namespace rocks::ui

namespace rocks::editor {

// 새 레벨 스크립트 클래스가 컴파일되기를 기다렸다가 레벨에 지정한다(Docs/Design/LevelScript 11.10절
// "열기 명령"). 기다리는 동안 알림을 띄우고, 클래스가 생기지 않는 까닭을 알림에 적은 채 계속
// 기다린다. 한 번에 하나만 기다린다. UI 스레드 전용이다.
//
// 끝나는 때: 지정함, 사용자가 Cancel을 누름, 레벨을 닫거나 다른 레벨을 엶, 그사이 레벨에 다른 레벨
// 스크립트가 생김, End. 레벨을 다시 열어야 적용되는 프로그램(SparksProgramChange::Blocked)이면
// 다른 레벨을 여는 동안에도 남고, 그 레벨로 돌아오면 지정한다.
//
// 사용 예:
//   auto started = wait_.Start(context, plan.toolName.View(), plan.file.View());
//   ... 셸 프레임마다 wait_.Update(), 셸에서 떨어지기 전에 wait_.End() ...
class LevelScriptWait final {
public:
    explicit LevelScriptWait(Allocator& allocator) noexcept;
    ~LevelScriptWait() noexcept;

    LevelScriptWait(const LevelScriptWait&) = delete;
    LevelScriptWait& operator=(const LevelScriptWait&) = delete;

    // 열린 레벨에 도구 이름이 toolName인 클래스를 지정한다. 이미 등록되어 있으면 바로 지정하고
    // 끝난다. 아니면 기다린다. file은 그 클래스의 파일이다. 앞서 기다리던 것은 끝낸다. context가
    // 가리키는 것은 End까지 산다. 오류: levels, types, sparks가 없거나 열린 레벨이 없음
    // InvalidArgument, 할당 실패.
    Result<void> Start(const LevelEditorMenuContext& context, StringView toolName,
                       StringView file) noexcept;

    // 셸 프레임마다 부른다. 레벨이나 레벨 스크립트가 바뀌었으면 끝내고, 저장 컴파일의 상태를 알림에
    // 옮기고, 미뤄 둔 지정을 다시 해 본다.
    void Update() noexcept;

    // 미뤄 둔 지정이 있어 다음 프레임이 바로 필요한지다.
    bool NeedsFrames() const noexcept;

    // 기다리기를 끝내고 알림을 지운다. 파일은 그대로다. 기다리지 않으면 아무것도 하지 않는다.
    void End() noexcept;

    bool IsWaiting() const noexcept {
        return waiting_;
    }

    // level에 지정하려고 기다리는지다.
    bool IsWaitingFor(AssetId level) const noexcept {
        return waiting_ && level_ == level;
    }

    // 기다리는 클래스의 파일이다(기다리지 않으면 비어 있다).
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
    // 클래스가 있으면 지정한다. 지금 바꿀 수 없으면 다음 프레임으로 미룬다.
    void TryAssign() noexcept;
    void ShowNotice() noexcept;
    // 클래스가 아직 생기지 않거나 지정하지 못한 까닭이다. 없으면 파일 경로다.
    Text Reason() const noexcept;
    void ShowReason() noexcept;
    bool HasOtherScript() const noexcept;
    // 알림을 지정했다는 글로 바꾸고 사라지게 한다.
    void FinishNotice() noexcept;
    void Release() noexcept;

    Allocator& allocator_;
    LevelEditorMenuContext context_{};
    AssetId level_{};
    String toolName_;
    String file_;
    WeakPtr<ui::NotificationItem> notice_;
    DelegateHandle changed_{};
    // 등록된 클래스를 지정하지 못한 까닭이다. 다음 프로그램이 적용되면 지운다.
    Text assignProblem_;
    // 마지막으로 받은 알림과 마지막으로 본 상태다.
    SparksProgramChange change_ = SparksProgramChange::Applied;
    SparksCompileState compile_ = SparksCompileState::Ready;
    bool waiting_ = false;
    bool retry_ = false;
    // 막힌 채로 다른 레벨을 열었다. 돌아오면 다시 지정해 본다.
    bool away_ = false;
};

} // namespace rocks::editor
