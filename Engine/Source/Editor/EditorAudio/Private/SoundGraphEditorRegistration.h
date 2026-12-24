#pragma once

#include "SoundGraphEditorPreferences.h"
#include "SoundGraphEditorWindow.h"

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHook.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <Object/AssetId.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class GraphVisualRegistry;
class MenuRegistry;
class ShellExtensions;
class SoundPreviewPlayer;

// 노드 종류 등록부의 deleter다. 등록부를 가리키는 그래프 세션을 닫지 못했을 때 소유를 놓을 수
// 있도록 UniquePtr 기본 deleter를 쓰지 않는다.
struct SoundGraphNodesDeleter {
    Allocator* allocator = nullptr;

    void operator()(soundgraph::SoundGraphNodeRegistry* nodes) const noexcept;
};

// SoundGraph·SoundGraphPatch 편집기의 셸 등록이다(Docs/Design/AudioSystem 3.60a.4절): 명령 셋,
// 툴바 둘, 편집기 둘, 저장 전 hook 둘이다. 에셋 종류는 AudioEditorRegistration이 올리고 만들기만
// 여기 Create로 잇는다. 소유 스레드 전용이다.
//
// 사용 예:
//   SoundGraphEditorRegistration editors(allocator);
//   (void)editors.Register({.extensions = extensions, .kinds = kinds, .commands = commands,
//                           .menus = menus, .notifications = notifications, .player = player},
//                           lease);
//   editors.Release();
class SoundGraphEditorRegistration final {
public:
    // 셸 재료다. Release까지 산다.
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        EditorCommands& commands;
        MenuRegistry& menus;
        EditorNotifications& notifications;
        SoundPreviewPlayer& player;
    };

    explicit SoundGraphEditorRegistration(Allocator& allocator) noexcept;
    ~SoundGraphEditorRegistration() noexcept;

    SoundGraphEditorRegistration(const SoundGraphEditorRegistration&) = delete;
    SoundGraphEditorRegistration& operator=(const SoundGraphEditorRegistration&) = delete;

    // 오류: 두 번 AlreadyExists, 각 등록의 오류. 실패하면 올린 것을 모두 놓는다.
    Result<void> Register(const Shell& shell, const ModuleLease& lease) noexcept;

    // 열린 편집기 창의 내용과 그래프 세션을 닫고 모두 놓는다. 올리지 않았으면 할 일이 없다.
    void Release() noexcept;

    // 열린 창의 밀린 자동 검사를 한다(셸 프레임 확장이 부른다 — 3.60a.5절).
    void Tick() noexcept;
    // 검사할 것이 있어 다음 프레임이 필요한지다.
    bool NeedsFrames() const noexcept;

    // content를 내용으로 하는 창이다(없으면 빈 참조). self-test와 시험이 쓴다.
    SharedPtr<SoundGraphEditorWindow> WindowOf(const ui::Element& content) const noexcept;

    // 새 SoundGraph나 SoundGraphPatch를 만들어 저장한다(종류 만들기 — 편집기는 열지 않는다).
    // 실패는 셸 알림으로도 띄운다. 오류: 등록 전이거나 열린 에셋 세션이 없음 NotReady,
    // CreateAsset의 오류.
    Result<AssetId> Create(const AssetCreateArgs& args) noexcept;

    SoundGraphEditorPreferences& Preferences() noexcept {
        return preferences_;
    }

    // SoundGraph의 저장 전 hook이다: 참조 배열을 문서에 맞춘다. 연 패키지는 열어 둔다. 실패하면
    // 저장도 실패한다.
    static Result<void> SyncReferences(const AssetPreSaveArgs& args) noexcept;

    // SoundGraphPatch의 저장 전 hook이다: 이 저장으로 배열이 낡는 SoundGraph가 있으면 알림 하나로
    // 이름을 보여 준다. 찾지 못해도 저장을 막지 않는다(Warning 로그).
    void NoticeStaleGraphs(const AssetPreSaveArgs& args) noexcept;

private:
    Result<void> RegisterCommands(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterToolBars(MenuRegistry& menus, const ModuleLease& lease) noexcept;
    Result<void> RegisterEditor(SoundGraphEditorKind kind, const ModuleLease& lease,
                                ShellExtensionToken& out) noexcept;
    Result<void> RegisterPreSaves(const ModuleLease& lease) noexcept;
    // 노드 등록부와 색 테이블을 만든다(첫 창이나 첫 만들기). names는 에셋 Registry의 pool이다.
    Result<void> EnsureNodes(NamePool* names) noexcept;
    void ReleaseNodes() noexcept;
    Result<AssetEditorContent> Make(SoundGraphEditorKind kind,
                                    const AssetEditorArgs& args) noexcept;
    Result<void> KeepWindow(const SharedPtr<SoundGraphEditorWindow>& window) noexcept;
    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    AssetKindRegistry* kinds_ = nullptr;
    EditorCommands* commands_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    SoundPreviewPlayer* player_ = nullptr;
    SoundGraphEditorPreferences preferences_;
    // 첫 Register가 만들고 다시 올릴 때도 같은 것을 쓴다. 열린 창의 명령 목록이 함께 쥔다.
    SharedPtr<ui::CommandSet> commandSet_;
    UniquePtr<soundgraph::SoundGraphNodeRegistry, SoundGraphNodesDeleter> nodes_;
    SharedPtr<const GraphVisualRegistry> visuals_;
    // 만든 창이다(프레임 검사와 self-test가 돈다). 닫힌 것은 다음 창을 만들 때 치운다.
    Array<WeakPtr<SoundGraphEditorWindow>> windows_;
    CommandSetToken commandsToken_;
    MenuOwnerToken menuOwner_;
    ShellExtensionToken graphEditor_;
    ShellExtensionToken patchEditor_;
    ShellExtensionToken graphPreSave_;
    ShellExtensionToken patchPreSave_;
};

} // namespace rocks::editor
