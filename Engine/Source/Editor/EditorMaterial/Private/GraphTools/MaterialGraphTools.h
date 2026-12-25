#pragma once

#include "MaterialPreviewState.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphHideUnrelated.h>
#include <ToolElements/Dialogs/AppReturnType.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphCommandList;

} // namespace rocks::nodegraph

namespace rocks::ui {
class MessageDialog;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphViewModel;
class MaterialEditorPreferences;
class MaterialNodeAssets;

// 머티리얼 그래프를 정리하는 도구다(Docs/Design/MaterialEditor 13.3절): 쓰이지 않는 노드 지우기,
// 맞지 않는 샘플러 고치기, 연결 없는 핀 숨기기, 관련 없는 노드 흐리게 하기, 고른 조건에서 쓰이지
// 않는 노드 흐리게 하기(14.3절). 창 명령이 약하게 잡는다.
//
// 사용 예:
//   auto tools = SharedPtr<MaterialGraphTools>::TryMake(allocator, allocator);
//   (void)tools.Value()->Start({.canvas = canvas, .assets = nodeAssets, .catalog = &catalog,
//                               .preferences = &preferences, .shaper = shaper,
//                               .outputType = outputType});
//   tools.Value()->Update();   // 프레임마다
//   tools.Value()->CleanUp();  // 명령
//   tools.Value()->Stop();     // 모델을 놓기 전
//
// 스레드: UI 스레드 전용이다.
class MaterialGraphTools final {
public:
    // 묻는 창 대신 답을 정한다(시험·self-test). 고칠 노드 수를 받아 고칠지 준다.
    using QuestionHook = Delegate<bool(usize count)>;

    // assets·catalog·preferences는 Stop까지 산다. outputType은 결과 노드 종류다.
    struct Args {
        SharedPtr<GraphCanvas> canvas;
        MaterialNodeAssets* assets = nullptr;
        const material::MaterialNodeCatalog* catalog = nullptr;
        MaterialEditorPreferences* preferences = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        Name outputType{};
    };

    explicit MaterialGraphTools(Allocator& allocator) noexcept;
    ~MaterialGraphTools() noexcept;

    MaterialGraphTools(const MaterialGraphTools&) = delete;
    MaterialGraphTools& operator=(const MaterialGraphTools&) = delete;

    // 저장된 값으로 시작한다. 한 번만 부른다. 오류: 빠진 재료 InvalidArgument, 이미 시작함
    // AlreadyExists, GraphHideUnrelated::Start와 MaterialPreviewState::Start의 오류.
    Result<void> Start(Args&& args) noexcept;
    // 물음을 닫고 캔버스에서 손을 뗀다(여러 번 불러도 된다).
    void Stop() noexcept;

    bool IsStarted() const noexcept {
        return started_;
    }

    // 창의 프레임마다 부른다.
    void Update() noexcept;

    // 결과에 쓰이지 않는 노드를 모두 지운다(undo 하나). 결과 노드가 없거나 읽기 전용이면 할 수
    // 없다. 지울 것이 없으면 아무 일도 하지 않는다. 실패는 Error 로그다.
    bool CanCleanUp() const noexcept;
    void CleanUp() noexcept;

    // 텍스처와 맞지 않는 샘플러 종류를 물어본 뒤 고친다(undo 하나). 고칠 것이 없으면 묻지 않는다.
    // 실패는 Error 로그다.
    bool CanFixSamplers() const noexcept;
    void FixSamplers() noexcept;

    // 연결 없는 핀을 숨긴다. 다음에 여는 창의 처음 값으로 저장한다.
    bool HidesUnconnectedPins() const noexcept {
        return hidesUnconnectedPins_;
    }

    void SetHidesUnconnectedPins(bool isHiding) noexcept;

    // 관련 없는 노드를 흐리게 한다. 다음에 여는 창의 처음 값으로 저장한다. 나머지 옵션은
    // Unrelated()에서 바꾸고 저장하지 않는다.
    void SetHidesUnrelated(bool isHiding) noexcept;

    GraphHideUnrelated& Unrelated() noexcept {
        return unrelated_;
    }

    const GraphHideUnrelated& Unrelated() const noexcept {
        return unrelated_;
    }

    // 고른 품질·기능 등급·정적 스위치에서 쓰이지 않는 노드를 흐리게 한다. 저장하지 않는다.
    MaterialPreviewState& PreviewState() noexcept {
        return previewState_;
    }

    const MaterialPreviewState& PreviewState() const noexcept {
        return previewState_;
    }

    void SetQuestionHook(QuestionHook&& hook) noexcept;

private:
    // 지금 고칠 수 있는 모델이다(없으면 null).
    SharedPtr<GraphViewModel> EditableModel() const noexcept;
    // 고칠 노드를 찾아 명령으로 만들고 그 수를 준다.
    Result<usize> BuildSamplerFixes(GraphViewModel& model,
                                    nodegraph::GraphCommandList& out) noexcept;
    void AskFixSamplers(usize count) noexcept;
    void AnswerFixSamplers(ui::AppReturnType answer) noexcept;
    void ApplySamplerFixes() noexcept;

    Allocator& allocator_;
    GraphHideUnrelated unrelated_;
    MaterialPreviewState previewState_;
    WeakPtr<GraphCanvas> canvas_;
    MaterialNodeAssets* assets_ = nullptr;
    const material::MaterialNodeCatalog* catalog_ = nullptr;
    MaterialEditorPreferences* preferences_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::MessageDialog> question_;
    QuestionHook hook_;
    bool hidesUnconnectedPins_ = false;
    bool started_ = false;
};

} // namespace rocks::editor
