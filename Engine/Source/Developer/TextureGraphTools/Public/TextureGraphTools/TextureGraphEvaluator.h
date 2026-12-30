#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <TextureGraphTools/TextureGraphCallMap.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <TextureGraphTools/TextureGraphOutput.h>
#include <TextureGraphTools/TextureGraphProblem.h>
#include <TextureGraphTools/TextureGraphProgram.h>
#include <TextureGraphTools/TextureImage.h>
#include <TextureGraphTools/TextureImageLoader.h>

// 텍스처 그래프 문서의 그림을 CPU에서 계산한다(Docs/Design/TextureGraph.ko.md 6장). 편집기의
// 미리보기와 텍스처 내보내기가 같은 계산을 쓴다. 노드의 좌표와 길이가 그림 크기에 대한 비율이라
// 작은 미리보기가 큰 결과와 같은 모양이다.
//
// 필요한 노드만 입력부터 차례로 계산하고, 다 쓴 중간 그림은 바로 놓는다.
//
// 사용 예:
//   TextureGraphEvaluator evaluator(allocator, nodes);
//   evaluator.SetLoader(&loader);
//   TextureGraphProblem problem;
//   if (auto opened = evaluator.Open(graph.document, problem); !opened) { ... }
//   Array<TextureGraphOutput> outputs(allocator);
//   (void)evaluator.CollectOutputs(outputs, problem);
//   TextureImage image(allocator);
//   (void)evaluator.Evaluate(outputs[0].node, 0, 256, 256, image, problem);
//
// 오류: 문서의 문제는 InvalidArgument와 problem이다. 그 밖의 오류(할당 실패 등)는 problem이
// None이다.
//
// 스레드: 문서의 소유 스레드에서 부른다. scheduler를 주면 행 계산만 worker에 나눈다. 부른 함수는 다
// 끝난 뒤에 돌아온다.
// 수명: allocator, nodes, loader, scheduler는 이 값보다 오래 산다. 문서는 Open부터 마지막 호출까지
// 바뀌지 않아야 한다. allocator는 여러 스레드의 할당을 지원해야 한다.
namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::texturegraph {

class ROCKS_TEXTUREGRAPHTOOLS_API TextureGraphEvaluator {
public:
    TextureGraphEvaluator(Allocator& allocator, const TextureGraphNodeRegistry& nodes) noexcept;

    TextureGraphEvaluator(const TextureGraphEvaluator&) = delete;
    TextureGraphEvaluator& operator=(const TextureGraphEvaluator&) = delete;

    // Texture 노드가 쓸 읽기다. null이면 에셋을 고른 Texture 노드가 TextureNotLoaded다.
    void SetLoader(TextureImageLoader* loader) noexcept {
        loader_ = loader;
    }

    // 행 계산을 나눌 worker다. null이면 부른 스레드가 모두 계산한다.
    void SetScheduler(WorkerScheduler* scheduler) noexcept {
        scheduler_ = scheduler;
    }

    // 문서의 주 그래프를 연다. 접힌 노드와 부르는 노드는 펴서 본다. 부르는
    // 그래프는 SetLoader의 loader가 읽으므로 그보다 먼저 준다. 다시 부르면 새 문서로 바뀐다.
    Result<void> Open(const nodegraph::GraphDocument& document,
                      TextureGraphProblem& problem) noexcept;

    // Output 노드들의 설정을 노드 순서대로 out에 쓴다(앞 내용은 지운다). 이름이 겹치거나 에셋
    // 이름에 쓸 수 없으면 problem이다.
    Result<void> CollectOutputs(Array<TextureGraphOutput>& out,
                                TextureGraphProblem& problem) noexcept;

    // node의 output번째 출력 그림을 width x height로 계산해 out에 쓴다. Output 노드면 그 입력
    // 그림이다. 모든 화소가 같은 색이면 out은 1x1일 수 있다. 오류: 연 문서가 없으면 NotReady,
    // node나 출력이 없으면 NotFound, 크기 0 InvalidArgument.
    Result<void> Evaluate(Guid node, usize output, uint32 width, uint32 height, TextureImage& out,
                          TextureGraphProblem& problem) noexcept;

    // Evaluate가 계산할 그림을 GPU가 계산할 순서로 out에 쓴다(앞 내용은 지운다). Texture 노드의
    // 에셋은 여기서 읽어 out에 담는다. 오류는 Evaluate와 같다.
    //
    // 사용 예:
    //   TextureGraphProgram program(allocator);
    //   (void)evaluator.Record(outputs[0].node, 0, 1024, 1024, program, problem);
    Result<void> Record(Guid node, usize output, uint32 width, uint32 height,
                        TextureGraphProgram& out, TextureGraphProblem& problem) noexcept;

    // node의 그림을 정하는 것(node와 그 입력 쪽 모든 노드의 종류, 값, 연결)의 지문이다. 같은
    // 실행에서 지문이 같으면 그림이 같으므로 미리보기가 바뀌지 않은 노드를 건너뛴다. Texture 노드가
    // 읽는 에셋의 내용은 들어 있지 않다. 저장하지 않는다. 오류는 Evaluate와 같다.
    //
    // 사용 예:
    //   uint64 now = 0;
    //   if (evaluator.Sign(node, now, problem) && now == shown) { continue; }
    Result<void> Sign(Guid node, uint64& out, TextureGraphProblem& problem) noexcept;

private:
    // output이 잇는 Output Settings 노드다. 없으면 null이다.
    const nodegraph::GraphNode* FindSettings(Guid output) const noexcept;
    // 부른 그래프 안의 문제를 부르는 노드의 문제로 옮기고 done을 돌려준다.
    Result<void> Report(Result<void>&& done, TextureGraphProblem& problem) const noexcept;

    Allocator* allocator_;
    const TextureGraphNodeRegistry* nodes_;
    TextureImageLoader* loader_ = nullptr;
    WorkerScheduler* scheduler_ = nullptr;
    // 연 그래프다. 접힌 노드나 부르는 노드가 있었으면 flat_이고, 없었으면 문서의 것이다.
    const nodegraph::Graph* graph_ = nullptr;
    nodegraph::Graph flat_;
    TextureGraphCallMap calls_;
};

} // namespace rocks::texturegraph
