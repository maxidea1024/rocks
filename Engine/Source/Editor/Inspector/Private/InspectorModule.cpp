#include "InspectorActorLayout.h"
#include "InspectorLog.h"
#include "InspectorPanel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorShellApi/EditorShell.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorModuleApi.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <PlatformWindow/Clipboard.h>

namespace rocks::editor {

namespace {

// 모듈 이름이다(패널 owner).
constexpr StringView InspectorModuleName = "Inspector";
constexpr LocalizedTextDesc InspectorName{"Strata.Inspector", "Panel.Inspector", "Inspector"};
// 패널 ID다(29장 STD107 — UE Details 탭).
constexpr StringView InspectorPanelId = "Inspector";
// 기본 자리는 Outliner 아래다(UE 기본 배치 오른쪽 아래 — Outliner 패널 ID는 LevelEditor 상수와
// 같다).
constexpr StringView OutlinerPanelId = "Outliner";
constexpr float InspectorShare = 0.6f;

bool CheckInspectorPanel(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
    auto* panel = ui::ElementCast<InspectorPanel>(&content);
    if (panel == nullptr) {
        Log::Error(LogInspector,
                   "Shell self-test check failed: the Inspector content is an InspectorPanel");
        return false;
    }

    return panel->SelfCheck(context);
}

// Inspector 모듈 객체다(29장 STD107·STD112): 값 칸 등록부(기본 공장)·클래스 배치 등록부(Actor 기본
// 배치 — ST6d 세부 3)를 갖고 InspectorModuleApi로 내놓으며 셸 Inspector 패널을
// 등록한다. 내릴 때 패널을 먼저 닫고(토큰) 등록부를 비운다.
class InspectorModule final : public InspectorModuleApi {
public:
    InspectorModule() noexcept
        : editors_(allocator_), layouts_(allocator_), viewState_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogInspector, "The Inspector needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto registered = RegisterDefaultValueEditors(editors_);
        if (registered) {
            registered = RegisterDefaultClassLayouts(layouts_);
        }

        if (!registered) {
            Log::Error(LogInspector,
                       "The Inspector value editors and layouts could not be registered ({Error})",
                       ErrorCodeName(registered.Error()));
            (void)editors_.UnregisterOwner(InspectorDefaultEditorsOwner);
            (void)layouts_.UnregisterOwner(InspectorDefaultLayoutsOwner);
            return registered;
        }

        auto token = shell->Extensions().RegisterPanel(
            {.panel = {.id = InspectorPanelId,
                       .displayName = InspectorName,
                       .owner = InspectorModuleName,
                       .makeContent =
                           PanelContentFactory::CreateRaw(this, &InspectorModule::MakePanel)},
             .placement = {.relativeTo = OutlinerPanelId,
                           .side = ui::DockSide::Bottom,
                           .share = InspectorShare},
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateStatic(&CheckInspectorPanel)});
        if (!token) {
            Log::Error(LogInspector, "The Inspector panel could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            (void)editors_.UnregisterOwner(InspectorDefaultEditorsOwner);
            (void)layouts_.UnregisterOwner(InspectorDefaultLayoutsOwner);
            return Result<void>::Failure(token.Error());
        }

        token_ = Move(token.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        // 패널(값 칸 sync 위임 — 이 모듈 코드)을 먼저 닫는다.
        token_.Reset();
        (void)editors_.UnregisterOwner(InspectorDefaultEditorsOwner);
        (void)layouts_.UnregisterOwner(InspectorDefaultLayoutsOwner);
    }

    InspectorClassLayouts& ClassLayouts() noexcept override {
        return layouts_;
    }

    InspectorValueEditors& ValueEditors() noexcept override {
        return editors_;
    }

private:
    Result<SharedPtr<ui::Element>> MakePanel(const PanelContext& context) noexcept {
        if (context.levels == nullptr || !context.shaper) {
            Log::Error(LogInspector,
                       "The Inspector panel needs the shell level session and text shaper");
            return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        }

        const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                    .writeClipboardText = &platform::WriteClipboardText};
        auto panel = SharedPtr<InspectorPanel>::TryMake(
            context.allocator, context.allocator, *context.levels, context.shaper, platform,
            editors_, layouts_,
            InspectorAssetContext{.assets = context.assets, .browsing = context.assetBrowsing},
            viewState_, settings_);
        if (!panel) {
            return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
        }

        if (auto ready = panel.Value()->Initialize(); !ready) {
            Log::Error(LogInspector, "The Inspector panel could not be built ({Error})",
                       ErrorCodeName(ready.Error()));
            return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
        }

        return Result<SharedPtr<ui::Element>>::Success(panel.Value());
    }

    SystemAllocator allocator_;
    InspectorValueEditors editors_;
    // 클래스 배치 등록부다(29장 ST6d 세부 2·3 — 기본 배치는 Actor Transform).
    InspectorClassLayouts layouts_;
    // Inspector 패널 보기의 설정·펼침 기억이다(패널을 닫았다 열어도 같다 — 29장 ST6c1 세부 8).
    InspectorViewState viewState_;
    // Inspector 사용자 설정이다(배율 잠금 — 보기마다가 아니라 하나, 29장 ST6d2c2).
    InspectorUserSettings settings_{};
    ShellExtensionToken token_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::InspectorModule, Inspector)
