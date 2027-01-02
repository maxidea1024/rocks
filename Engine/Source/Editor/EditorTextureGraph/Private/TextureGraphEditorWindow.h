#pragma once

#include "TextureGraphExport.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <GraphView/GraphAssetField.h>
#include <GraphView/GraphPinValueWriter.h>
#include <Inspector/InspectorAssetContext.h>
#include <NodeGraphTools/GraphActions.h>
#include <Object/AssetId.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::nodegraph {

struct GraphTextContext;

} // namespace rocks::nodegraph

namespace rocks::texturegraph {

class TextureGraphGpuQueue;
class TextureGraphNodeRegistry;

} // namespace rocks::texturegraph

namespace rocks::ui {

class CommandList;
class CommandSet;
class DockManager;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class EditorMaterialModuleApi;
class EditorNotifications;
class GraphCanvas;
class GraphPalette;
class GraphSessionModel;
class GraphVisualRegistry;
class MaterialBakery;
class TextureGraphExportDialog;
class TextureGraphPreviews;
struct PanelSelfCheckContext;

// 창 하나를 지을 재료다. 포인터가 가리키는 것은 창 내용의 Release까지 산다.
struct TextureGraphEditorWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    SharedPtr<ui::CommandSet> commandSet;
    texturegraph::TextureGraphNodeRegistry* nodes = nullptr;
    SharedPtr<const GraphVisualRegistry> visuals;
    EditorNotifications* notifications = nullptr;
    // 그림 계산을 나눌 worker다. null이면 한 스레드로 계산한다.
    WorkerScheduler* scheduler = nullptr;
    // 머티리얼을 굽는 것을 만든다. null이면 머티리얼 노드를 계산하지 못한다.
    EditorMaterialModuleApi* materials = nullptr;
    // 캔버스의 편집 명령 셋이다(셸의 Generic·GraphEditor).
    const ui::CommandSet* generic = nullptr;
    const ui::CommandSet* graphEditor = nullptr;
};

// 텍스처 그래프 편집기의 창 내용이다(Docs/Design/TextureGraph.ko.md 7.1절): 왼쪽 위 Preview와 3D
// Preview, 왼쪽 아래 Palette와 Histogram, 가운데 그래프다. 노드의 값은 노드의 핀에서 바로 고친다.
//
// 사용 예(편집기 공장):
//   auto window = SharedPtr<TextureGraphEditorWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build(args); !built) { ... }
//   content.element = SharedPtr<ui::Element>(window.Value()->Docks());
//   content.release = ...;   // window->Release()
//
// 수명: host가 쥔 release가 이 객체를 쥔다. 캔버스와 명령 목록은 host 메뉴 문맥 때문에 더 오래 살
// 수 있다. Release 뒤의 캔버스에는 모델이 없고 명령은 꺼진다. UI 스레드 전용이다.
class TextureGraphEditorWindow final {
public:
    explicit TextureGraphEditorWindow(Allocator& allocator) noexcept;
    ~TextureGraphEditorWindow() noexcept;

    TextureGraphEditorWindow(const TextureGraphEditorWindow&) = delete;
    TextureGraphEditorWindow& operator=(const TextureGraphEditorWindow&) = delete;

    // 탭과 명령을 짓는다. 오류: 재료가 모자람 InvalidArgument, 셸의 그래프 편집 기반이나 캔버스
    // 명령 셋이 없음 NotReady, 그래프 세션·캔버스·독 영역의 오류. 실패하면 지은 것을 놓는다.
    Result<void> Build(const TextureGraphEditorWindowArgs& args) noexcept;

    // 그래프와 미리보기를 놓는다. 두 번째부터는 할 일이 없다.
    void Release() noexcept;

    // 바뀐 미리보기를 다시 만든다(셸 프레임마다).
    void Update() noexcept;
    bool NeedsFrames() const noexcept;

    // 내보낼 출력을 고르는 창을 연다. 고르면 ExportTextures를 부른다. 그래프에 문제가 있으면 창
    // 대신 알림을 띄운다. 오류: 그래프의 문제, 출력이 없음 NotFound, 창을 열지 못함, Release 뒤에는
    // NotReady다.
    Result<void> OpenExportDialog() noexcept;

    TextureGraphExportDialog* ExportDialog() const noexcept {
        return exportDialog_.Get();
    }

    // 내보내기 창에서 끄지 않은 출력을 텍스처로 내보내고 결과를 셸 알림으로 보인다. 머티리얼을 굽는
    // 중이면 끝난 뒤 저절로 다시 하고, 알림도 그때 띄운다. 오류: ExportTextureGraph와 같고, Release
    // 뒤에는 NotReady다.
    Result<void> ExportTextures(TextureGraphExportResult& result) noexcept;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    // 캔버스의 GraphEditor 명령 목록이다(툴바 Auto Arrange).
    SharedPtr<ui::CommandList> ElementCommands() const noexcept;

    GraphCanvas* Canvas() const noexcept {
        return canvas_.Get();
    }

    GraphPalette* Palette() const noexcept {
        return palette_.Get();
    }

    TextureGraphPreviews* Previews() const noexcept {
        return previews_.Get();
    }

    // 셸 self-test의 내용 검사다: Home, 연결선 모양, 이어 보기, 미리보기 계산을 본다. 실패는 Error
    // 로그와 거짓이다. 문서는 바꾸지 않는다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

private:
    Result<void> BuildGraph(const TextureGraphEditorWindowArgs& args) noexcept;
    Result<void> BuildPreviews(const TextureGraphEditorWindowArgs& args) noexcept;
    Result<void> BuildPalette(const TextureGraphEditorWindowArgs& args) noexcept;
    Result<void> BuildDocks(const TextureGraphEditorWindowArgs& args) noexcept;
    Result<void> BuildCommands(const TextureGraphEditorWindowArgs& args) noexcept;
    // Texture 핀의 에셋 칸을 만든다.
    Result<GraphAssetField> MakeAssetField(GraphAssetFieldArgs&& args) noexcept;
    // 부를 그래프를 고르면 노드의 핀도 그 그래프에 맞춘다.
    Result<void> FollowPinValue(const GraphPinValuePlace& place, const nodegraph::GraphNode& node,
                                const nodegraph::GraphPinValue* value,
                                nodegraph::GraphCommandList& out) noexcept;
    // 부르는 그래프가 바뀌었으면 노드들의 핀을 다시 맞춘다. 다른 편집이 열려 있으면 다음에 한다.
    void RefreshCalls() noexcept;
    TextureGraphExportArgs MakeExportArgs() const noexcept;
    // 머티리얼을 기다렸다 내보낸다고 알린다.
    void NoticeWaiting() noexcept;
    void NoticeExport(const Result<void>& done, const TextureGraphExportResult& result) noexcept;

    Allocator& allocator_;
    const texturegraph::TextureGraphNodeRegistry* nodes_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    WorkerScheduler* scheduler_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    EditDocument* document_ = nullptr;
    InspectorAssetContext assetContext_{};
    AssetId asset_{};
    SharedPtr<GraphSessionModel> model_;
    SharedPtr<GraphCanvas> canvas_;
    SharedPtr<GraphPalette> palette_;
    // 팔레트가 글을 빌리므로 팔레트의 내용과 함께 산다.
    Array<nodegraph::GraphActionEntry> paletteEntries_;
    // 셸이 장면을 그리지 않으면(시험) null이다. previews_가 쓴다.
    SharedPtr<texturegraph::TextureGraphGpuQueue> gpu_;
    // 셸이 머티리얼을 그릴 수 없으면 null이다. previews_가 쓴다.
    SharedPtr<MaterialBakery> bakery_;
    SharedPtr<TextureGraphPreviews> previews_;
    SharedPtr<ui::DockManager> docks_;
    SharedPtr<ui::CommandList> commands_;
    // 캔버스 클립보드가 쓰는 조각 글 문맥이다. 캔버스에서 뗀 뒤 놓는다.
    SharedPtr<nodegraph::GraphTextContext> clipboardText_;
    // 노드의 핀을 맞출 때 본 previews_의 AssetRevision이다.
    uint64 callsRevision_ = 0;
    // 내보내기 창이다. 처음 열 때 만든다.
    SharedPtr<TextureGraphExportDialog> exportDialog_;
    // 내보내기 창에서 끈 Output 노드들이다. 창을 다시 열어도 그대로다.
    Array<Guid> skippedOutputs_;
    // 머티리얼이 준비되면 다시 할 내보내기가 있다. 그 까닭을 들은 bakery의 Revision이다.
    bool exportWaits_ = false;
    uint64 exportRevision_ = 0;
    bool released_ = false;
};

} // namespace rocks::editor
