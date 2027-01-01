#include "ShellSelfTestUnsavedEdits.h"

#include "ShellAssetEditing.h"
#include "ShellAssetEditors.h"
#include "ShellAssets.h"
#include "ShellCapture.h"
#include "ShellPixelChecks.h"
#include "ShellSelfTestMeshMaterial.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Menus/ShellMenuToolBar.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditSession.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <NodeGraph/GraphCommand.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

constexpr StringView UnsavedEditMaterialPath = "/Engine/Editor/Tests/M_AssetRefreshBefore";
constexpr StringView UnsavedEditMeshPath = "/Engine/BasicShapes/Cube";
constexpr StringView UnsavedEditCopyDirectory = "/Game/SelfTest/UnsavedEdits";
// 시험 머티리얼의 노드다(M_AssetRefreshBefore.rmaterial): 방출 색에 이은 빨강과 잇지 않은 파랑.
constexpr Guid UnsavedEditRedNode{0x0c49, 0x0001000000000003};
constexpr Guid UnsavedEditBlueNode{0x0c49, 0x0001000000000004};
constexpr StringView UnsavedEditBeforeFileName = "UnsavedEditBefore.ppm";
constexpr StringView UnsavedEditShownFileName = "UnsavedEditShown.ppm";
constexpr StringView UnsavedEditNotAppliedFileName = "MaterialApplyBefore.ppm";
constexpr StringView UnsavedEditAppliedFileName = "MaterialApplyAfter.ppm";
constexpr StringView UnsavedEditApplyButton = "Apply";
// 화면이 바뀌기를 기다리는 상한(초)이다. 셰이더를 처음 컴파일하는 시간을 넉넉히 덮는다.
constexpr double UnsavedEditWaitSeconds = 300.0;
// 구가 그 색으로 보인다고 볼 최소 픽셀 수는 창 넓이를 이것으로 나눈 값이다. 미리보기의 구는 창
// 크기와 상관없이 창 넓이의 약 0.75%이고, 노드 제목·핀·축의 색은 작은 창에서도 그보다 훨씬 적다.
constexpr uint32 UnsavedEditColorDivisor = 200;
// 한 채널이 이보다 밝고 다른 두 채널의 두 배보다 크면 그 색이다.
constexpr uint32 UnsavedEditColorFloor = 100;

// 창 그림에서 빨강·파랑으로 보이는 픽셀 수다.
struct ColorCount {
    uint32 red = 0;
    uint32 blue = 0;
    // 물체가 그 색이라고 볼 최소 픽셀 수다(창 크기를 따른다).
    uint32 enough = 0;
};

bool IsMostly(uint32 value, uint32 first, uint32 second) noexcept {
    return value > UnsavedEditColorFloor && value > first * 2 && value > second * 2;
}

ColorCount CountColors(const ShellImageView& image) noexcept {
    ColorCount count;
    count.enough = image.width * image.height / UnsavedEditColorDivisor;
    for (uint32 y = 0; y < image.height; ++y) {
        for (uint32 x = 0; x < image.width; ++x) {
            const Color color = image.At(x, y);
            count.red += IsMostly(color.r, color.g, color.b) ? 1 : 0;
            count.blue += IsMostly(color.b, color.r, color.g) ? 1 : 0;
        }
    }

    return count;
}

// 셸 프레임을 그리며 isReached가 참인 화면을 기다려 image에 둔다. 로드가 남은 화면은 받지 않는다.
// 상한을 넘거나 찍지 못하면 거짓이다.
bool WaitForColors(ui::UiWindowSet& windows, ui::UiWindow& window,
                   const ShellSceneRendering& scenes, ShellImage& image, ColorCount& count,
                   const auto& isReached) noexcept {
    const uint64 start = platform::MonotonicTicks();
    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    while (static_cast<double>(platform::MonotonicTicks() - start) / frequency <
           UnsavedEditWaitSeconds) {
        if (!DrawShellFrames(windows) || !CaptureShellWindow(windows, window, image)) {
            return false;
        }

        count = CountColors(image.View());
        if (!scenes.IsContentLoading() && isReached(count)) {
            return true;
        }
    }

    Log::Error(LogEditorFramework,
               "The window stayed at {Red} red and {Blue} blue pixels ({Enough} are enough)",
               count.red, count.blue, count.enough);
    return false;
}

// 빨간 노드에서 나온 연결을 파란 노드로 옮긴다(그래프 편집기가 쓰는 명령 — 저장하지 않는다).
bool ConnectBlue(Allocator& allocator, ShellAssetEditors& assetEditors, EditorPackageSet& packages,
                 const AssetDocument& document) noexcept {
    GraphEditing* graphs = assetEditors.Editing().Graphs();
    GraphCommands* commands = assetEditors.Editing().GraphCommandsOf();
    auto material = packages.Registry().FindChild(packages.Access(), document.Package(), "");
    GraphEditSession* session = graphs != nullptr && material
                                    ? graphs->Find(document.GetAssetId(), material.Value())
                                    : nullptr;
    if (commands == nullptr || session == nullptr) {
        Log::Error(LogEditorFramework, "The self-test material has no graph session");
        return false;
    }

    nodegraph::GraphCommandList list(allocator);
    {
        auto read = session->Read();
        if (!read) {
            Log::Error(LogEditorFramework,
                       "The self-test material graph could not be read ({Error})",
                       ErrorCodeName(read.Error()));
            return false;
        }

        for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
            for (const nodegraph::GraphEdge& edge : graph.edges) {
                if (!(edge.fromNode == UnsavedEditRedNode)) {
                    continue;
                }

                nodegraph::GraphEdge blue = edge;
                blue.fromNode = UnsavedEditBlueNode;
                if (!list.Disconnect(graph.id, edge) || !list.Connect(graph.id, blue)) {
                    return false;
                }
            }
        }
    }

    CommandHeader header;
    header.document = document.Id();
    nodegraph::GraphCommandFailure failure;
    const CommandResult written =
        commands->Execute(header, material.Value(), list, "Connect Blue", &failure);
    if (list.Size() == 0 || written.status != CommandStatus::Success) {
        Log::Error(LogEditorFramework,
                   "The self-test material graph could not be changed ({Count} commands, {Error}, "
                   "{Reason})",
                   static_cast<uint64>(list.Size()), ErrorCodeName(written.error),
                   nodegraph::GraphCommandReasonName(failure.reason));
        return false;
    }

    return true;
}

// 창 툴바에서 이름이 name인 단추를 누른다. 없거나 꺼져 있으면 거짓이다.
bool PressToolBarButton(const ShellAssetEditors& assetEditors, AssetId asset,
                        StringView name) noexcept {
    const ShellMenuToolBar* row = assetEditors.FindToolBar(asset);
    const ui::ToolBar* toolBar = row != nullptr ? row->Current() : nullptr;
    const usize count = toolBar != nullptr ? toolBar->BlockCount() : 0;
    for (usize at = 0; at < count; ++at) {
        const ui::ToolBarBlock* block = toolBar->BlockAt(at);
        if (block == nullptr || block->label.SourcePattern() != name) {
            continue;
        }

        if (!block->execute.IsBound() ||
            (block->canExecute.IsBound() && !block->canExecute.Execute())) {
            return false;
        }

        block->execute.Execute();
        return true;
    }

    return false;
}

// 저장하지 않은 변경 검사의 창 둘과 그 그림이다. 머티리얼 창은 편집을 바로 보이고, 그 머티리얼을
// 쓰는 메시 창은 레벨처럼 적용한 모습을 보인다.
class UnsavedEditsCheck {
public:
    UnsavedEditsCheck(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                      AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                      const ShellSceneRendering& scenes) noexcept
        : allocator_(allocator), windows_(windows), assets_(assets), kinds_(kinds),
          assetEditors_(assetEditors), scenes_(scenes), image_(allocator) {
    }

    bool Run() noexcept {
        material_ = OpenCopy(UnsavedEditMaterialPath);
        if (Expect(!material_.IsNull(), "the test material copy opens in the material editor")) {
            CheckEdits();
            Expect(Close(material_), "the material copy window closes");
        }

        if (!mesh_.IsNull()) {
            Expect(Close(mesh_), "the cube copy window closes");
        }

        return passed_;
    }

private:
    bool Expect(bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Unsaved edits self-test check failed: {Check}", what);
            passed_ = false;
        }

        return condition;
    }

    // 엔진 에셋을 /Game에 복사해 편집기로 연다. 실패하면 null이다.
    AssetId OpenCopy(StringView path) noexcept {
        AssetOperationReport report(allocator_);
        auto made = assets_.Session().Copy(path, UnsavedEditCopyDirectory, report);
        auto entry = assets_.Session().Service().Index().FindById(report.id);
        const bool opened = made && entry && kinds_.Open(entry.Value()->type, report.id).IsOk() &&
                            DrawShellFrames(windows_) &&
                            assetEditors_.FindWindow(report.id) != nullptr &&
                            assetEditors_.FindDocument(report.id) != nullptr;
        return opened ? report.id : AssetId{};
    }

    bool Close(AssetId asset) noexcept {
        return assetEditors_.Close(asset).IsOk() && DrawShellFrames(windows_) &&
               assetEditors_.FindWindow(asset) == nullptr;
    }

    // asset 창이 isReached의 색이 되기를 기다린다. 마지막 색은 count다.
    bool Shows(AssetId asset, ColorCount& count, const auto& isReached) noexcept {
        ui::UiWindow* window = assetEditors_.FindWindow(asset);
        return window != nullptr &&
               WaitForColors(windows_, *window, scenes_, image_, count, isReached);
    }

    bool ShowsRed(AssetId asset, const ColorCount& red) noexcept {
        ColorCount count;
        return Shows(asset, count, [&red](const ColorCount& now) noexcept {
            return now.red + now.enough > red.red && now.blue < red.blue + now.enough;
        });
    }

    bool ShowsBlue(AssetId asset, const ColorCount& red) noexcept {
        ColorCount count;
        return Shows(asset, count, [&red](const ColorCount& now) noexcept {
            return now.blue > red.blue + now.enough && now.red + now.enough < red.red;
        });
    }

    bool ShowsFirstRed(AssetId asset, ColorCount& red) noexcept {
        return Shows(asset, red,
                     [](const ColorCount& now) noexcept { return now.red > now.enough; });
    }

    bool Capture(StringView name) noexcept {
        return WriteShellCapture(allocator_, image_, name);
    }

    CommandStatus Undo() noexcept {
        CommandHeader header;
        header.document = assetEditors_.FindDocument(material_)->Id();
        return assetEditors_.Editing().Commands().Undo(header).status;
    }

    void CheckEdits() noexcept {
        const AssetIndex& index = assets_.Session().Service().Index();
        EditorPackageSet& packages = assets_.Session().Packages();
        const PackageFingerprint saved = index.FindById(material_).Value()->fingerprint;
        ColorCount material;
        if (!Expect(ShowsFirstRed(material_, material), "the material preview is red") ||
            !Expect(Capture(UnsavedEditBeforeFileName), "the red preview capture is written")) {
            return;
        }

        ColorCount mesh;
        mesh_ = OpenCopy(UnsavedEditMeshPath);
        String path(allocator_);
        const bool named = path.TryAssign(index.FindById(material_).Value()->path.View()).IsOk();
        if (!Expect(!mesh_.IsNull(), "the cube copy opens in the static mesh editor") ||
            !Expect(named && SetSelfTestMeshMaterial(allocator_, assets_, assetEditors_, mesh_,
                                                     path.View()),
                    "the cube copy takes the material copy") ||
            !Expect(ShowsFirstRed(mesh_, mesh), "the cube is red")) {
            return;
        }

        if (!Expect(ConnectBlue(allocator_, assetEditors_, packages,
                                *assetEditors_.FindDocument(material_)),
                    "the material graph takes the blue color") ||
            !Expect(ShowsBlue(material_, material), "the preview turns blue without saving") ||
            !Expect(Capture(UnsavedEditShownFileName), "the blue preview capture is written")) {
            return;
        }

        const EditorPackageInfo* package = packages.Find(material_);
        auto unchanged = index.FindById(material_);
        Expect(package != nullptr && package->dirty && unchanged &&
                   unchanged.Value()->fingerprint == saved,
               "the material file is still the saved one");
        Expect(ShowsRed(mesh_, mesh) && Capture(UnsavedEditNotAppliedFileName),
               "the cube keeps the applied material");
        if (Expect(PressToolBarButton(assetEditors_, material_, UnsavedEditApplyButton),
                   "the Apply button is on after the change")) {
            Expect(ShowsBlue(mesh_, mesh) && Capture(UnsavedEditAppliedFileName),
                   "the cube turns blue after Apply");
            Expect(!PressToolBarButton(assetEditors_, material_, UnsavedEditApplyButton),
                   "the Apply button is off after Apply");
        }

        Expect(Undo() == CommandStatus::Success, "the graph change is undone");
        Expect(ShowsRed(material_, material), "the preview turns red again after undo");
        Expect(ShowsBlue(mesh_, mesh), "the cube keeps the applied material after undo");
    }

    Allocator& allocator_;
    ui::UiWindowSet& windows_;
    ShellAssets& assets_;
    AssetKindRegistry& kinds_;
    ShellAssetEditors& assetEditors_;
    const ShellSceneRendering& scenes_;
    ShellImage image_;
    AssetId material_{};
    AssetId mesh_{};
    bool passed_ = true;
};

} // namespace

bool RunUnsavedEditsSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                             AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                             const ShellSceneRendering& scenes) noexcept {
    return UnsavedEditsCheck(allocator, windows, assets, kinds, assetEditors, scenes).Run();
}

} // namespace rocks::editor
