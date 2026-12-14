#include "GraphGalleryPage.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorShellApi/EditorShell.h>
#include <GraphView/GraphEditorCommands.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// 모듈 이름이다(갤러리 쪽 owner).
constexpr StringView GraphViewModuleName = "GraphView";
// 부품 갤러리 쪽이다(Docs/Design/NodeGraph 11.4절 NG5b3).
constexpr StringView GraphGalleryPageId = "NodeGraph";
constexpr TextLiteral GraphGalleryPageName = Loc("GraphView.Gallery.NodeGraph", "Node Graph");

bool CheckGraphGalleryPage(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
    auto* page = ui::ElementCast<GraphGalleryPage>(&content);
    if (page == nullptr) {
        Log::Error(LogGraphView, "Shell self-test check failed: the node graph gallery page "
                                 "content is a GraphGalleryPage");
        return false;
    }

    return page->SelfCheck(context);
}

// 그래프 화면 모듈 객체다(Docs/Design/NodeGraph 11장): 그래프 편집기 명령 셋(Strata.GraphEditor)과
// 부품 갤러리 "Node Graph" 쪽을 셸에 등록하고 내릴 때 토큰을 놓는다(쪽이 열려 있으면 셸이 닫는다).
// 쪽마다 자기 표본(문서·등록표)을 쥐며 노드 종류 등록은 Startup lease의 사본을 쓴다.
class GraphViewModule final : public ModuleImplementation {
public:
    GraphViewModule() noexcept : commandSet_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogGraphView, "The graph view module needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 명령 셋을 쪽보다 먼저 올린다(쪽 내용이 열 때 셋을 찾는다).
        if (auto commands = RegisterCommands(*shell, context); !commands) {
            Shutdown();
            return commands;
        }

        // 쪽 만들기 함수가 lease 사본을 쥔다(셸이 등록을 쥐는 동안 — 표본 노드 종류 등록에 넘긴다).
        auto page = shell->Extensions().RegisterGalleryPage(
            {.id = GraphGalleryPageId,
             .displayName = GraphGalleryPageName,
             .owner = GraphViewModuleName,
             .makeContent = PanelContentFactory::CreateLambda(
                 [lease = context.Lease()](const PanelContext& panelContext) noexcept {
                     return MakeGalleryPage(panelContext, lease);
                 }),
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateStatic(&CheckGraphGalleryPage)});
        if (!page) {
            Log::Error(LogGraphView,
                       "The node graph gallery page could not be registered ({Error})",
                       ErrorCodeName(page.Error()));
            Shutdown();
            return Result<void>::Failure(page.Error());
        }

        galleryToken_ = Move(page.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        galleryToken_.Reset();
        commandsToken_.Reset();
        // 부모(Generic)는 셸이 쥐므로 다음 Startup이 FindSet으로 다시 잇는다(SetParent 수명 계약).
        (void)commandSet_.SetParent(nullptr);
    }

private:
    // 그래프 편집기 명령 셋을 정의하고 등록한다(GD-V71). 정의는 한 번 만든다(다시 시작하면 같은
    // 정의를 올린다). 부모는 Generic 셋이다(단축키 겹침 검사 범위 — UE 문맥은 부모 없음).
    Result<void> RegisterCommands(EditorShell& shell, ModuleStartContext& context) noexcept {
        if (auto defined = DefineGraphEditorCommands(commandSet_); !defined) {
            Log::Error(LogGraphView, "The graph editor commands could not be defined ({Error})",
                       ErrorCodeName(defined.Error()));
            return defined;
        }

        const ui::CommandSet* generic = shell.Commands().FindSet(GenericCommandSetName);
        if (generic == nullptr) {
            Log::Warning(LogGraphView, "The graph editor commands have no Generic command set to "
                                       "check shortcut clashes against");
        }

        if (auto parented = commandSet_.SetParent(generic); !parented) {
            Log::Error(LogGraphView,
                       "The graph editor commands could not take the Generic parent ({Error})",
                       ErrorCodeName(parented.Error()));
            return parented;
        }

        auto token =
            shell.Commands().RegisterSet(GraphEditorCommandSetName, commandSet_, context.Lease());
        if (!token) {
            Log::Error(LogGraphView, "The graph editor commands could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        commandsToken_ = Move(token.Value());
        return Result<void>::Success();
    }

    static Result<SharedPtr<ui::Element>> MakeGalleryPage(const PanelContext& context,
                                                          const ModuleLease& lease) noexcept {
        auto page = SharedPtr<GraphGalleryPage>::TryMake(context.allocator, context.allocator,
                                                         context.shaper, lease);
        if (!page) {
            return Result<SharedPtr<ui::Element>>::Failure(page.Error());
        }

        if (auto ready = page.Value()->Initialize(context.commands); !ready) {
            return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
        }

        return Result<SharedPtr<ui::Element>>::Success(page.Value());
    }

    SystemAllocator allocator_;
    ui::CommandSet commandSet_;
    CommandSetToken commandsToken_;
    ShellExtensionToken galleryToken_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::GraphViewModule, GraphView)
