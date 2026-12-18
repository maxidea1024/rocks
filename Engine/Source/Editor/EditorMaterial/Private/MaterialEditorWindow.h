#pragma once

#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::nodegraph {
class NodeTypeRegistry;
} // namespace rocks::nodegraph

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

// 머티리얼 편집기 창 하나를 지을 재료다. editor는 host의 공장 인자, commandSet은 편집기 명령 셋
// (Strata.MaterialEditor — 창 명령 목록이 공유 소유로 쥔다), extensions는 세부 공장(Inspector),
// registry는 그래프 결합의 노드 종류 등록부(편집기 catalog — 결과 노드 종류 이름이 없으면 Build가
// Error와 NotReady), generic·graphEditor는 캔버스 명령 셋(셸이 늘 등록한다 — 없으면 Build가
// NotReady)이다. 포인터 재료는 창 내용의 release까지 산다.
struct MaterialEditorWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    SharedPtr<ui::CommandSet> commandSet;
    ShellExtensions* extensions = nullptr;
    nodegraph::NodeTypeRegistry* registry = nullptr;
    // 캔버스 그래프 색 테이블이다(ME1c2b 세부 5 — 없으면 Build InvalidArgument).
    SharedPtr<const GraphVisualRegistry> visuals;
    const ui::CommandSet* generic = nullptr;
    const ui::CommandSet* graphEditor = nullptr;
};

// 머티리얼 편집기 창 내용이다(Docs/Design/MaterialEditor 5.8절 ME1c1 — UE FMaterialEditor의 탭
// 셋). 독 영역 하나에 Viewport(자리 글)·Details(Inspector 세부 공장 — 머티리얼 객체)·Graph(그래프
// 세션 캔버스) 탭을 등록하고 기본 배치(왼쪽 기둥 0.2 — 위 Viewport·아래 Details 1:1, 가운데 Graph,
// Viewport·Graph 탭 줄 숨김)로 연다. Release는 캔버스 모델·세부 내용을 놓는다(그 뒤
// 문서·명령·객체를 쓰지 않는다 — AssetEditorContent 계약). 소유 스레드 전용이다.
//
// 수명: 독 영역·탭 내용은 창이 쥔다(탭 생성기가 내용 SharedPtr과 세부 내용의 lease를 쥔다 — 창이
// 부서질 때까지 Inspector 코드를 보존한다). 이 객체는 host가 쥔 release가 쥐고 release 뒤 부서진다.
// 창 명령 목록은 host 메뉴 문맥이 창이 닫힐 때까지 쥐므로 이 객체를 잡지 않는다(캔버스를 약하게
// 잡는다 — MaterialEditorCommands.h).
class MaterialEditorWindow final {
public:
    explicit MaterialEditorWindow(Allocator& allocator) noexcept;
    ~MaterialEditorWindow() noexcept;

    MaterialEditorWindow(const MaterialEditorWindow&) = delete;
    MaterialEditorWindow& operator=(const MaterialEditorWindow&) = delete;

    // 탭 셋을 짓는다. 오류: 그래프 기반(graphs·graphCommands)이나 명령 셋(generic·graphEditor)이
    // 없음 NotReady, 재료가 모자람 InvalidArgument, 세부 공장·그래프 세션·모델·캔버스·독 영역의
    // 오류(지은 내용·모델은 놓는다 — 그래프 세션은 남는다: 세션은 창보다 오래 살고 패키지 닫기나
    // 모듈 Shutdown이 닫는다, 5.1절).
    Result<void> Build(const MaterialEditorWindowArgs& args) noexcept;

    // 캔버스 모델과 세부 내용을 놓는다(한 번 — 두 번째는 아무것도 하지 않는다).
    void Release() noexcept;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    GraphCanvas* Canvas() const noexcept {
        return canvas_.Get();
    }

    // Details 탭 내용이다(Inspector 세부 — 시험·self-test).
    const SharedPtr<ui::Element>& Details() const noexcept {
        return details_.element;
    }

    // 창 명령 목록이다(편집기 셋 — Home·연결선 Curve·Line, 5.8절 ME1c2 세부 3).
    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    // 캔버스 GraphEditor 목록이다(host가 메뉴·툴바 문맥에만 단다 — ME1c2 세부 4).
    SharedPtr<ui::CommandList> ElementCommands() const noexcept;

    // 셸 self-test 내용 검사다(5.8절 ME1c2 세부 9): Home이 결과 노드 하나를 골라 가운데에 두고
    // 배율을 지키는지, Line·Curve 명령이 연결선 모양과 체크를 바꾸는지, 툴바 Auto Arrange(캔버스
    // GraphEditor 목록)가 배치를 바꾸고 undo 하나로 되돌아가는지 본다. 실패는 Error 로그와
    // 거짓이다.
    bool SelfCheck() noexcept;

private:
    Result<void> BuildGraph(const MaterialEditorWindowArgs& args) noexcept;
    Result<void> BuildDocks(const MaterialEditorWindowArgs& args) noexcept;
    Result<void> BuildCommands(const MaterialEditorWindowArgs& args) noexcept;
    bool HasModel() const noexcept;
    // 지금 그래프 배치의 노드 자리를 문서 순서대로 담는다(Auto Arrange 전후 비교 — 모델이 없거나
    // 읽지 못하면 false).
    bool LayoutPositions(Array<Vec2>& positions) const noexcept;

    Allocator& allocator_;
    AssetDetailsContent details_{};
    SharedPtr<GraphSessionModel> model_;
    SharedPtr<GraphCanvas> canvas_;
    SharedPtr<ui::Element> viewport_;
    SharedPtr<ui::DockManager> docks_;
    // 창 명령 목록이다(캔버스를 약하게 잡는다 — 이 창보다 오래 산다,
    // MakeMaterialEditorCommandList).
    SharedPtr<ui::CommandList> commands_;
    bool released_ = false;
};

} // namespace rocks::editor
