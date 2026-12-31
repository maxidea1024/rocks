#include "ShellSelfTestAnimationGraph.h"

#include "ShellAssetEditors.h"
#include "ShellAssets.h"
#include "ShellCapture.h"
#include "ShellMenuBar.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Object/TypeRegistry.h>
#include <UiFramework/Application/Commands.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace shell_self_test_animation_graph {

// EditorFramework는 편집기 모듈에 의존하지 않으므로 이름으로 찾는다.
constexpr StringView ToolName = "AnimationGraph";
constexpr StringView EditorName = "AnimationGraphEditor";
constexpr StringView GraphPath = "/Game/SelfTest/AG_SelfTest";
constexpr StringView OpenedCapture = "AnimationGraphWindow.ppm";
constexpr StringView ReopenedCapture = "AnimationGraphWindowReopened.ppm";

class AnimationGraphCheck {
public:
    AnimationGraphCheck(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                        AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                        const ShellExtensions& extensions) noexcept
        : allocator_(allocator), windows_(windows), assets_(assets), kinds_(kinds),
          assetEditors_(assetEditors), extensions_(extensions) {
    }

    bool Run(AssetId mesh) noexcept {
        auto type = assets_.Types().AcquireByToolName(
            Span<const char>(ToolName.Data(), ToolName.ByteCount()));
        if (!Expect(type.IsOk(), "the animation graph type is registered")) {
            return false;
        }

        type_ = type.Value().Schema().id;
        const auto made = extensions_.MakeAssetEditorSample(
            type_, AssetEditorSampleArgs{.path = GraphPath, .skeletalMesh = mesh});
        if (!Expect(made.IsOk(), "an animation graph is made for the skinned mesh")) {
            return false;
        }

        graph_ = made.Value();
        if (Open(OpenedCapture)) {
            Expect(CheckContent(/*isNew*/ true), "the graph editor builds and plays a graph");
            Save();
        }

        Expect(Close(), "the graph window closes");
        // 다시 열 때 파일을 읽게 한다.
        const auto dropped = assets_.Session().Packages().Close(graph_);
        if (Expect(dropped.IsOk(), "the saved graph package closes") && Open(ReopenedCapture)) {
            Expect(CheckContent(/*isNew*/ false), "the reopened graph is the saved one");
        }

        Expect(Close(), "the reopened graph window closes");
        return passed_;
    }

private:
    bool Expect(bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Animation graph self-test check failed: {Check}", what);
            passed_ = false;
        }

        return condition;
    }

    bool Open(StringView fileName) noexcept {
        const bool opened = kinds_.Open(type_, graph_).IsOk() && DrawShellFrames(windows_);
        return Expect(opened && assetEditors_.FindWindow(graph_) != nullptr &&
                          assetEditors_.FindContent(graph_) != nullptr &&
                          assetEditors_.FindEditorName(graph_) == EditorName,
                      "the graph opens in the animation graph editor") &&
               Expect(Capture(fileName), "the graph window is captured");
    }

    bool Capture(StringView fileName) noexcept {
        ui::UiWindow* const window = assetEditors_.FindWindow(graph_);
        ShellImage image(allocator_);
        return window != nullptr && DrawShellFrames(windows_) &&
               CaptureShellWindow(windows_, *window, image) &&
               WriteShellCapture(allocator_, image, fileName);
    }

    // 창 모듈의 검사다. 새 그래프면 창이 내용을 채우고, 아니면 보기만 한다.
    bool CheckContent(bool isNew) noexcept {
        return extensions_.RunAssetEditorSelfCheck(
            type_, *assetEditors_.FindContent(graph_),
            {.scratchProject = isNew,
             .capture = PanelSelfCheckCapture::CreateLambda(
                 [this](StringView fileName) noexcept { return Capture(fileName); }),
             .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
                 [this]() noexcept { return DrawShellFrames(windows_); })});
    }

    // 창의 Save 단추와 같은 명령이다.
    void Save() noexcept {
        const ShellMenuBar* const bar = assetEditors_.FindMenuBar(graph_);
        const ui::CommandList* const commands =
            bar != nullptr ? bar->FillContext().FindCommands(AssetEditorSaveCommand) : nullptr;
        const bool saved = commands != nullptr && commands->IsEnabled(AssetEditorSaveCommand) &&
                           commands->Execute(AssetEditorSaveCommand) && DrawShellFrames(windows_);
        const EditorPackageInfo* const package = assets_.Session().Packages().Find(graph_);
        Expect(saved && package != nullptr && !package->dirty, "Save writes the edited graph");
    }

    bool Close() noexcept {
        return assetEditors_.FindWindow(graph_) == nullptr ||
               (assetEditors_.Close(graph_).IsOk() && DrawShellFrames(windows_) &&
                assetEditors_.FindWindow(graph_) == nullptr);
    }

    Allocator& allocator_;
    ui::UiWindowSet& windows_;
    ShellAssets& assets_;
    AssetKindRegistry& kinds_;
    ShellAssetEditors& assetEditors_;
    const ShellExtensions& extensions_;
    TypeId type_{};
    AssetId graph_{};
    bool passed_ = true;
};

} // namespace shell_self_test_animation_graph

bool RunAnimationGraphSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                               AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                               const ShellExtensions& extensions, AssetId mesh) noexcept {
    return shell_self_test_animation_graph::AnimationGraphCheck(allocator, windows, assets, kinds,
                                                                assetEditors, extensions)
        .Run(mesh);
}

} // namespace rocks::editor
