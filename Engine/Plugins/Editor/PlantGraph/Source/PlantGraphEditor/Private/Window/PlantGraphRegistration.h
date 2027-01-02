#pragma once

#include "../Instance/PlantInstanceCreation.h"
#include "../Instance/PlantInstanceWindow.h"
#include "../Subgraph/PlantGraphNavigator.h"
#include "PlantGraphWindow.h"

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <Object/AssetId.h>
#include <Task/WorkerScheduler.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class EditorViewportModuleApi;
class GraphVisualRegistry;
class MenuRegistry;
class ShellExtensions;

} // namespace rocks::editor

namespace rocks::plant {

// 노드 종류 등록부의 deleter다. 등록부를 가리키는 그래프 세션을 닫지 못했을 때 소유를 놓을 수
// 있도록 UniquePtr 기본 deleter를 쓰지 않는다.
struct PlantGraphNodesDeleter {
    Allocator* allocator = nullptr;

    void operator()(PlantGraphNodeRegistry* nodes) const noexcept;
};

// 식물 그래프 편집기의 셸 등록이다(Docs/Design/Foliage 21.3절): 에셋 종류, 명령 셋, 툴바, 편집기,
// 프레임 확장이다. 노드 등록부, 색 테이블, worker는 첫 창이나 첫 만들기 때 만든다.
// 소유 스레드 전용이다.
//
// 사용 예:
//   PlantGraphRegistration editors(allocator);
//   (void)editors.Register({.extensions = extensions, .kinds = kinds, .commands = commands,
//                           .menus = menus, .notifications = notifications}, lease);
//   editors.Release();
class PlantGraphRegistration final {
public:
    // 셸 재료다. Release까지 산다.
    struct Shell {
        editor::ShellExtensions& extensions;
        editor::AssetKindRegistry& kinds;
        editor::EditorCommands& commands;
        editor::MenuRegistry& menus;
        editor::EditorNotifications& notifications;
        // 없으면 창에 Preview Scene Settings 탭이 없다.
        editor::EditorViewportModuleApi* viewports = nullptr;
    };

    explicit PlantGraphRegistration(Allocator& allocator) noexcept;
    ~PlantGraphRegistration() noexcept;

    PlantGraphRegistration(const PlantGraphRegistration&) = delete;
    PlantGraphRegistration& operator=(const PlantGraphRegistration&) = delete;

    // 오류: 두 번 AlreadyExists, 각 등록의 오류. 실패하면 올린 것을 모두 놓는다.
    Result<void> Register(const Shell& shell, const ModuleLease& lease) noexcept;

    // 열린 편집기 창의 내용과 그래프 세션을 닫고 모두 놓는다. 올리지 않았으면 할 일이 없다.
    void Release() noexcept;

    // 열린 창을 갱신한다(셸 프레임 확장이 부른다).
    void Tick() noexcept;
    bool NeedsFrames() const noexcept;

    // content를 내용으로 하는 창이다(없으면 빈 참조). self-test와 시험이 쓴다.
    SharedPtr<PlantEditorWindow> WindowOf(const ui::Element& content) const noexcept;
    SharedPtr<PlantGraphWindow> GraphWindowOf(const ui::Element& content) const noexcept;
    SharedPtr<PlantInstanceWindow> InstanceWindowOf(const ui::Element& content) const noexcept;

    // 새 PlantGraph를 만들어 저장한다(종류 만들기 — 편집기는 열지 않는다). 실패는 셸 알림으로도
    // 띄운다. 오류: 등록 전이거나 열린 에셋 세션이 없음 NotReady, CreateAsset의 오류.
    Result<AssetId> Create(const editor::AssetCreateArgs& args) noexcept;

    // 인스턴스를 만드는 것이다.
    PlantInstanceCreation& Instances() noexcept {
        return creation_;
    }

private:
    Result<void> RegisterKind(const ModuleLease& lease) noexcept;
    Result<void> RegisterCommands(const ModuleLease& lease) noexcept;
    Result<void> RegisterToolBar(editor::MenuRegistry& menus, const ModuleLease& lease) noexcept;
    Result<void> RegisterEditor(const ModuleLease& lease) noexcept;
    Result<void> RegisterFrame(const ModuleLease& lease) noexcept;
    // 노드 등록부와 색 테이블을 만든다. names는 에셋 Registry의 pool이다.
    Result<void> EnsureNodes(NamePool* names) noexcept;
    // 식물 계산을 나눌 worker다. 만들지 못하면 null이고 한 스레드로 계산한다.
    WorkerScheduler* EnsureWorkers() noexcept;
    void ReleaseNodes() noexcept;
    Result<editor::AssetEditorContent> Make(const editor::AssetEditorArgs& args) noexcept;
    Result<editor::AssetEditorContent> MakeInstance(const editor::AssetEditorArgs& args) noexcept;
    // 열린 그래프 창에서 노드를 보인다.
    bool Reveal(const PlantGraphPlace& place) noexcept;
    bool SelfCheck(ui::Element& content, const editor::PanelSelfCheckContext& context) noexcept;

    Allocator& allocator_;
    PlantInstanceCreation creation_;
    // 창이 빌려 쓴다.
    PlantGraphNavigator navigator_;
    editor::ShellExtensions* extensions_ = nullptr;
    editor::AssetKindRegistry* kinds_ = nullptr;
    editor::EditorCommands* commands_ = nullptr;
    editor::EditorNotifications* notifications_ = nullptr;
    editor::EditorViewportModuleApi* viewports_ = nullptr;
    // 첫 Register가 만들고 다시 올릴 때도 같은 것을 쓴다. 열린 창의 명령 목록이 함께 쥔다.
    SharedPtr<ui::CommandSet> commandSet_;
    UniquePtr<PlantGraphNodeRegistry, PlantGraphNodesDeleter> nodes_;
    SharedPtr<const editor::GraphVisualRegistry> visuals_;
    WorkerScheduler workers_;
    bool workersStarted_ = false;
    // 만든 창이다. 닫힌 것은 다음 창을 만들 때 치운다.
    Array<WeakPtr<PlantGraphWindow>> windows_;
    Array<WeakPtr<PlantInstanceWindow>> instances_;
    editor::AssetKindToken kind_;
    editor::AssetKindToken instanceKind_;
    editor::CommandSetToken commandsToken_;
    editor::MenuOwnerToken menuOwner_;
    editor::ShellExtensionToken editor_;
    editor::ShellExtensionToken instanceEditor_;
    editor::ShellExtensionToken frame_;
};

} // namespace rocks::plant
