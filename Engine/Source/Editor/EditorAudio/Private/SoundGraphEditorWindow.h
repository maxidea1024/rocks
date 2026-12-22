#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <Object/AssetId.h>

namespace rocks::nodegraph {

struct GraphTextContext;

} // namespace rocks::nodegraph

namespace rocks::soundgraph {

class SoundGraphNodeRegistry;

} // namespace rocks::soundgraph

namespace rocks::ui {

class CommandList;
class CommandSet;
class DockManager;
class Element;

} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphSessionModel;
class GraphVisualRegistry;
class ShellExtensions;
class SoundPreviewPlayer;

// 창이 여는 문서의 종류다.
enum class SoundGraphEditorKind : uint8 {
    Graph,
    // 재생 명령이 없다.
    Patch
};

// 창 하나를 지을 재료다. 포인터가 가리키는 것은 창 내용의 Release까지 산다.
struct SoundGraphEditorWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    SoundGraphEditorKind kind = SoundGraphEditorKind::Graph;
    SharedPtr<ui::CommandSet> commandSet;
    ShellExtensions* extensions = nullptr;
    soundgraph::SoundGraphNodeRegistry* nodes = nullptr;
    SharedPtr<const GraphVisualRegistry> visuals;
    SoundPreviewPlayer* player = nullptr;
    // 캔버스의 편집 명령 셋이다(셸의 Generic·GraphEditor).
    const ui::CommandSet* generic = nullptr;
    const ui::CommandSet* graphEditor = nullptr;
};

// SoundGraph·SoundGraphPatch 편집기의 창 내용이다(Docs/Design/AudioSystem 3.60a.4절): 왼쪽 Details,
// 가운데 그래프다. 에셋의 재생은 에셋 목록과 같은 SoundPreviewPlayer가 맡는다.
//
// 사용 예(편집기 공장):
//   auto window = SharedPtr<SoundGraphEditorWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build(args); !built) { ... }
//   content.element = SharedPtr<ui::Element>(window.Value()->Docks());
//   content.release = ...;   // window->Release()
//
// 수명: host가 쥔 release가 이 객체를 쥔다. 캔버스와 명령 목록은 host 메뉴 문맥 때문에 더 오래 살
// 수 있다. Release 뒤의 캔버스에는 모델이 없고 명령은 꺼진다. UI 스레드 전용이다.
class SoundGraphEditorWindow final {
public:
    explicit SoundGraphEditorWindow(Allocator& allocator) noexcept;
    ~SoundGraphEditorWindow() noexcept;

    SoundGraphEditorWindow(const SoundGraphEditorWindow&) = delete;
    SoundGraphEditorWindow& operator=(const SoundGraphEditorWindow&) = delete;

    // 탭과 명령을 짓는다. 오류: 재료가 모자람 InvalidArgument, 셸의 그래프 편집 기반이나 캔버스
    // 명령 셋이 없음 NotReady, 세부 패널·그래프 세션·캔버스·독 영역의 오류. 실패하면 지은 것을
    // 놓는다. 그래프 세션은 창보다 오래 살고 모듈이나 패키지가 닫는다.
    Result<void> Build(const SoundGraphEditorWindowArgs& args) noexcept;

    // 이 에셋의 재생을 멈추고 그래프와 세부 패널을 놓는다. 두 번째부터는 할 일이 없다.
    void Release() noexcept;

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

    AssetId Asset() const noexcept {
        return asset_;
    }

    // 셸 self-test의 내용 검사다: Home, 연결선 모양, 노드 메뉴, 복사·붙여넣기, Auto Arrange,
    // 재생·멈춤을 창 명령으로 돌리고 편집은 되돌린다. 실패는 Error 로그와 거짓이다.
    bool SelfCheck() noexcept;

private:
    Result<void> BuildGraph(const SoundGraphEditorWindowArgs& args) noexcept;
    Result<void> BuildDocks(const SoundGraphEditorWindowArgs& args) noexcept;
    Result<void> BuildCommands(const SoundGraphEditorWindowArgs& args) noexcept;
    bool SelfCheckView() noexcept;
    bool SelfCheckEdits() noexcept;
    bool SelfCheckPlayback() noexcept;
    // 보이는 그래프의 노드 수다. 읽지 못하면 거짓이다.
    bool CountNodes(usize& count) const noexcept;
    bool ReadPositions(Array<Vec2>& positions) const noexcept;
    // 보기 가운데에서 노드 메뉴를 열어 displayName 항목을 고른다.
    bool AddNodeFromMenu(StringView displayName) noexcept;

    Allocator& allocator_;
    SoundPreviewPlayer* player_ = nullptr;
    SoundGraphEditorKind kind_ = SoundGraphEditorKind::Graph;
    AssetId asset_{};
    AssetDetailsContent details_{};
    SharedPtr<GraphSessionModel> model_;
    SharedPtr<GraphCanvas> canvas_;
    SharedPtr<ui::DockManager> docks_;
    SharedPtr<ui::CommandList> commands_;
    // 캔버스 클립보드가 쓰는 조각 글 문맥이다. 캔버스에서 뗀 뒤 놓는다.
    SharedPtr<nodegraph::GraphTextContext> clipboardText_;
    Array<Name> outputTypes_;
    bool released_ = false;
};

} // namespace rocks::editor
