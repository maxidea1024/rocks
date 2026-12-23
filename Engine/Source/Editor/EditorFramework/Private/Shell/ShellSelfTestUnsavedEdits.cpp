#include "ShellSelfTestUnsavedEdits.h"

#include "ShellAssetEditing.h"
#include "ShellAssetEditors.h"
#include "ShellAssets.h"
#include "ShellCapture.h"
#include "ShellPixelChecks.h"

#include <EditorFramework/EditorFrameworkLog.h>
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
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

constexpr StringView UnsavedEditMaterialPath = "/Engine/Editor/Tests/M_AssetRefreshBefore";
constexpr StringView UnsavedEditCopyDirectory = "/Game/SelfTest/UnsavedEdits";
// 시험 머티리얼의 노드다(M_AssetRefreshBefore.rmaterial): 방출 색에 이은 빨강과 잇지 않은 파랑.
constexpr Guid UnsavedEditRedNode{0x0c49, 0x0001000000000003};
constexpr Guid UnsavedEditBlueNode{0x0c49, 0x0001000000000004};
constexpr StringView UnsavedEditBeforeFileName = "UnsavedEditBefore.ppm";
constexpr StringView UnsavedEditShownFileName = "UnsavedEditShown.ppm";
// 화면이 바뀌기를 기다리는 상한(초)이다. 셰이더를 처음 컴파일하는 시간을 넉넉히 덮는다.
constexpr double UnsavedEditWaitSeconds = 300.0;
// 구가 그 색으로 보인다고 볼 최소 픽셀 수다(구의 넓이보다 훨씬 작고 노드 제목·핀 색보다 크다).
constexpr uint32 UnsavedEditColorPixels = 4000;
// 한 채널이 이보다 밝고 다른 두 채널의 두 배보다 크면 그 색이다.
constexpr uint32 UnsavedEditColorFloor = 100;

// 창 그림에서 빨강·파랑으로 보이는 픽셀 수다.
struct ColorCount {
    uint32 red = 0;
    uint32 blue = 0;
};

bool IsMostly(uint32 value, uint32 first, uint32 second) noexcept {
    return value > UnsavedEditColorFloor && value > first * 2 && value > second * 2;
}

ColorCount CountColors(const ShellImageView& image) noexcept {
    ColorCount count;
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

    Log::Error(LogEditorFramework, "The material window stayed at {Red} red and {Blue} blue pixels",
               count.red, count.blue);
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

} // namespace

bool RunUnsavedEditsSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                             AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                             const ShellSceneRendering& scenes) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Unsaved edits self-test check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };

    AssetOperationReport report(allocator);
    auto made = assets.Session().Copy(UnsavedEditMaterialPath, UnsavedEditCopyDirectory, report);
    if (!expect(made && !report.id.IsNull(), "the test material copies into /Game")) {
        return false;
    }

    const AssetId copy = report.id;
    const AssetIndex& index = assets.Session().Service().Index();
    auto entry = index.FindById(copy);
    if (!expect(entry.IsOk(), "the material copy is in the asset index")) {
        return false;
    }

    const PackageFingerprint saved = entry.Value()->fingerprint;
    const bool opened = kinds.Open(entry.Value()->type, copy).IsOk() && DrawShellFrames(windows);
    ui::UiWindow* window = assetEditors.FindWindow(copy);
    const AssetDocument* document = assetEditors.FindDocument(copy);
    if (!expect(opened && window != nullptr && document != nullptr,
                "the material copy opens in the material editor")) {
        return false;
    }

    EditorPackageSet& packages = assets.Session().Packages();
    ShellImage image(allocator);
    ColorCount before;
    ColorCount count;
    bool isShown = expect(WaitForColors(windows, *window, scenes, image, before,
                                        [](const ColorCount& now) noexcept {
                                            return now.red > UnsavedEditColorPixels;
                                        }),
                          "the material preview is red") &&
                   expect(WriteShellCapture(allocator, image, UnsavedEditBeforeFileName),
                          "the red preview capture is written");
    isShown = isShown &&
              expect(ConnectBlue(allocator, assetEditors, packages, *document),
                     "the material graph takes the blue color") &&
              expect(WaitForColors(windows, *window, scenes, image, count,
                                   [&before](const ColorCount& now) noexcept {
                                       return now.blue > before.blue + UnsavedEditColorPixels &&
                                              now.red + UnsavedEditColorPixels < before.red;
                                   }),
                     "the preview turns blue without saving") &&
              expect(WriteShellCapture(allocator, image, UnsavedEditShownFileName),
                     "the blue preview capture is written");
    if (isShown) {
        const EditorPackageInfo* package = packages.Find(copy);
        auto unchanged = index.FindById(copy);
        expect(package != nullptr && package->dirty && unchanged &&
                   unchanged.Value()->fingerprint == saved,
               "the material file is still the saved one");
        CommandHeader header;
        header.document = document->Id();
        expect(assetEditors.Editing().Commands().Undo(header).status == CommandStatus::Success,
               "the graph change is undone");
        expect(WaitForColors(windows, *window, scenes, image, count,
                             [&before](const ColorCount& now) noexcept {
                                 return now.red + UnsavedEditColorPixels > before.red &&
                                        now.blue < before.blue + UnsavedEditColorPixels;
                             }),
               "the preview turns red again after undo");
    }

    expect(assetEditors.Close(copy).IsOk() && DrawShellFrames(windows) &&
               assetEditors.FindWindow(copy) == nullptr,
           "the material copy window closes");
    return passed;
}

} // namespace rocks::editor
