#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditorNotifications;
class EditorLevelSession;
class ShellExtensions;
class ShellTryoutState;
struct DocumentId;
struct PanelServices;

// 레벨 편집기의 편집 모드 관리자를 셸과 레벨 세션에 잇는다(Docs/Design/RocksStrata/
// 51-EditorModes.ko.md STD330·STD333·STD334·STD337).
//
// - 모드가 쓸 셸 재료와 편집할 수 없는 까닭(레벨 없음, Tryout 중)을 관리자에 준다.
// - 레벨을 닫기 직전과 셸 실행이 끝나기 직전에 모드를 Selection으로 돌린다.
// - 선택 명령이 새로 고르려는 대상을 활성 모드에 묻게 한다.
// - 모드를 켜지 못하면 셸 알림을 띄운다.
//
// 사용 예(LevelEditor 모듈):
//   modes_.Start(shell->Extensions(), shell->Notifications());   // Startup
//   modes_.Stop();                                               // Shutdown
//
// 수명: 셸 확장 등록부와 알림은 Stop까지 산다. 셸 UI 스레드 전용이다.
class LevelEditorModes final : private EditorModeListener, private EditorLevelSessionListener {
public:
    explicit LevelEditorModes(Allocator& allocator) noexcept;
    ~LevelEditorModes() noexcept;

    LevelEditorModes(const LevelEditorModes&) = delete;
    LevelEditorModes& operator=(const LevelEditorModes&) = delete;

    EditorModeManager& Manager() noexcept {
        return modes_;
    }

    // 셸에 잇는다. 두 번 부르면 AlreadyExists, 나머지는 할당 오류다. 실패하면 잇지 않은 상태다.
    Result<void> Start(ShellExtensions& extensions, EditorNotifications& notifications) noexcept;
    // 모드를 끝내고 셸에서 뗀다. 잇지 않았으면 아무 일도 없다.
    void Stop() noexcept;

private:
    void OnModeActivationFailed(EditorModeManager& modes, StringView id,
                                ErrorCode error) noexcept override;
    void OnLevelChanged(EditorLevelSession& session) noexcept override;
    void OnLevelClosing(EditorLevelSession& session) noexcept override;

    // 셸 재료다. 처음 물을 때 레벨 세션에 붙는다. 붙지 못하면 null이다(닫히는 레벨을 모르는 모드를
    // 켜지 않는다).
    const PanelServices* Services() noexcept;
    EditorModeBlock Block() const noexcept;
    // 세션과 Tryout 상태를 듣고 선택 거르기를 단다.
    Result<void> Connect(const PanelServices& services) noexcept;
    void Disconnect() noexcept;
    // document의 object를 새로 골라도 되는지다(활성 모드의 답).
    bool AllowsSelection(DocumentId document, ObjectHandle object) const noexcept;

    Allocator& allocator_;
    EditorModeManager modes_;
    ShellExtensions* extensions_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    // 듣고 있는 세션과 Tryout 상태다(셸 실행이 끝나기 직전에 뗀다).
    EditorLevelSession* session_ = nullptr;
    const ShellTryoutState* tryout_ = nullptr;
    DelegateHandle detaching_{};
    DelegateHandle tryoutChanged_{};
};

} // namespace rocks::editor
