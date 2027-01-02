#include "ShellSelfTestEditorSamples.h"

#include "ShellAssetEditors.h"
#include "ShellAssets.h"
#include "ShellCapture.h"
#include "ShellMenuBar.h"
#include "ShellSelfTestPlan.h"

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

namespace shell_self_test_editor_samples {

// 볼 편집기다. EditorFramework는 편집기 모듈에 의존하지 않으므로 이름으로 찾는다.
struct EditorSample {
    // 검사 이름이다(Docs/Design/RocksStrata 16.15절).
    StringView check;
    StringView toolName;
    StringView editorName;
    StringView path;
    StringView openedCapture;
    StringView reopenedCapture;
};

constexpr EditorSample EditorSamples[] = {
    {"Sample.AnimationGraph", "AnimationGraph", "AnimationGraphEditor",
     "/Game/SelfTest/AG_SelfTest", "AnimationGraphWindow.ppm", "AnimationGraphWindowReopened.ppm"},
    {"Sample.AnimationComposition", "AnimationComposition", "AnimationCompositionEditor",
     "/Game/SelfTest/AC_SelfTestPlayed", "AnimationCompositionWindowNew.ppm",
     "AnimationCompositionWindowReopened.ppm"},
    {"Sample.IkRig", "IkRig", "IkRigEditor", "/Game/SelfTest/IK_SelfTestSolved",
     "IkRigWindowNew.ppm", "IkRigWindowReopened.ppm"},
    {"Sample.Font", "Font", "FontEditor", "/Game/SelfTest/F_SelfTest", "FontWindow.ppm",
     "FontWindowReopened.ppm"},
    {"Sample.FontFace", "FontFace", "FontFaceEditor", "/Game/SelfTest/FF_SelfTest",
     "FontFaceWindow.ppm", "FontFaceWindowReopened.ppm"}};

class EditorSampleCheck {
public:
    EditorSampleCheck(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                      AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                      const ShellExtensions& extensions, const EditorSample& sample) noexcept
        : allocator_(allocator), windows_(windows), assets_(assets), kinds_(kinds),
          assetEditors_(assetEditors), extensions_(extensions), sample_(sample) {
    }

    bool Run(AssetId mesh) noexcept {
        auto type = assets_.Types().AcquireByToolName(
            Span<const char>(sample_.toolName.Data(), sample_.toolName.ByteCount()));
        if (!Expect(type.IsOk(), "the asset type is registered")) {
            return false;
        }

        type_ = type.Value().Schema().id;
        const auto made = extensions_.MakeAssetEditorSample(
            type_, AssetEditorSampleArgs{.path = sample_.path, .skeletalMesh = mesh});
        if (!Expect(made.IsOk(), "the sample asset is made")) {
            return false;
        }

        asset_ = made.Value();
        if (Open(sample_.openedCapture)) {
            Expect(CheckContent(/*isNew*/ true), "the editor edits and shows the asset");
            Save();
        }

        Expect(Close(), "the window closes");
        // 다시 열 때 파일을 읽게 한다.
        const auto dropped = assets_.Session().Packages().Close(asset_);
        if (Expect(dropped.IsOk(), "the saved package closes") && Open(sample_.reopenedCapture)) {
            Expect(CheckContent(/*isNew*/ false), "the reopened asset is the saved one");
        }

        Expect(Close(), "the reopened window closes");
        return passed_;
    }

private:
    bool Expect(bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "{Editor} self-test check failed: {Check}",
                       sample_.editorName, what);
            passed_ = false;
        }

        return condition;
    }

    bool Open(StringView fileName) noexcept {
        const bool opened = kinds_.Open(type_, asset_).IsOk() && DrawShellFrames(windows_);
        return Expect(opened && assetEditors_.FindWindow(asset_) != nullptr &&
                          assetEditors_.FindContent(asset_) != nullptr &&
                          assetEditors_.FindEditorName(asset_) == sample_.editorName,
                      "the asset opens in its editor") &&
               Expect(Capture(fileName), "the window is captured");
    }

    bool Capture(StringView fileName) noexcept {
        ui::UiWindow* const window = assetEditors_.FindWindow(asset_);
        ShellImage image(allocator_);
        return window != nullptr && DrawShellFrames(windows_) &&
               CaptureShellWindow(windows_, *window, image) &&
               WriteShellCapture(allocator_, image, fileName);
    }

    // 창 모듈의 검사다. 새 에셋이면 창이 내용을 채우고, 아니면 보기만 한다.
    bool CheckContent(bool isNew) noexcept {
        return extensions_.RunAssetEditorSelfCheck(
            type_, *assetEditors_.FindContent(asset_),
            {.scratchProject = isNew,
             .capture = PanelSelfCheckCapture::CreateLambda(
                 [this](StringView fileName) noexcept { return Capture(fileName); }),
             .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
                 [this]() noexcept { return DrawShellFrames(windows_); })});
    }

    // 창의 Save 단추와 같은 명령이다.
    void Save() noexcept {
        const ShellMenuBar* const bar = assetEditors_.FindMenuBar(asset_);
        const ui::CommandList* const commands =
            bar != nullptr ? bar->FillContext().FindCommands(AssetEditorSaveCommand) : nullptr;
        const bool saved = commands != nullptr && commands->IsEnabled(AssetEditorSaveCommand) &&
                           commands->Execute(AssetEditorSaveCommand) && DrawShellFrames(windows_);
        const EditorPackageInfo* const package = assets_.Session().Packages().Find(asset_);
        Expect(saved && package != nullptr && !package->dirty, "Save writes the edited asset");
    }

    bool Close() noexcept {
        return assetEditors_.FindWindow(asset_) == nullptr ||
               (assetEditors_.Close(asset_).IsOk() && DrawShellFrames(windows_) &&
                assetEditors_.FindWindow(asset_) == nullptr);
    }

    Allocator& allocator_;
    ui::UiWindowSet& windows_;
    ShellAssets& assets_;
    AssetKindRegistry& kinds_;
    ShellAssetEditors& assetEditors_;
    const ShellExtensions& extensions_;
    const EditorSample& sample_;
    TypeId type_{};
    AssetId asset_{};
    bool passed_ = true;
};

} // namespace shell_self_test_editor_samples

bool RunEditorSampleSelfTests(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                              AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                              const ShellExtensions& extensions, AssetId mesh,
                              ShellSelfTestPlan& plan) noexcept {
    using namespace shell_self_test_editor_samples;
    bool passed = true;
    for (const EditorSample& sample : EditorSamples) {
        if (!plan.Begin(sample.check)) {
            continue;
        }

        passed =
            EditorSampleCheck(allocator, windows, assets, kinds, assetEditors, extensions, sample)
                .Run(mesh) &&
            passed;
    }

    return passed;
}

} // namespace rocks::editor
