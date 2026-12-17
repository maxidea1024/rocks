#pragma once

#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::nodegraph {
class NodeTypeRegistry;
} // namespace rocks::nodegraph

namespace rocks::ui {
class CommandSet;
class DockManager;
class Element;
} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphSessionModel;
class ShellExtensions;

// 머티리얼 편집기 창 하나를 지을 재료다. editor는 host의 공장 인자, extensions는 세부 공장
// (Inspector), registry는 그래프 결합의 노드 종류 등록부(편집기 catalog), generic·graphEditor는
// 캔버스 명령 셋(셸이 늘 등록한다 — 없으면 Build가 NotReady)이다. 모두 창 내용의 release까지 산다.
struct MaterialEditorWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    ShellExtensions* extensions = nullptr;
    nodegraph::NodeTypeRegistry* registry = nullptr;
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
// 부서질 때까지 Inspector 코드를 보존한다). 이 객체는 host가 쥔 release가 쥔다.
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

private:
    Result<void> BuildGraph(const MaterialEditorWindowArgs& args) noexcept;
    Result<void> BuildDocks(const MaterialEditorWindowArgs& args) noexcept;

    Allocator& allocator_;
    AssetDetailsContent details_{};
    SharedPtr<GraphSessionModel> model_;
    SharedPtr<GraphCanvas> canvas_;
    SharedPtr<ui::Element> viewport_;
    SharedPtr<ui::DockManager> docks_;
    bool released_ = false;
};

} // namespace rocks::editor
