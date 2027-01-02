#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <TextureGraphTools/TextureGraphEvaluator.h>
#include <TextureGraphTools/TextureGraphProblem.h>
#include <TextureGraphTools/TextureImage.h>

namespace rocks::texturegraph {

class TextureGraphGpuQueue;

} // namespace rocks::texturegraph

namespace rocks::editor {

// 노드 그림 하나의 계산이다(Docs/Design/TextureGraph.ko.md 7.3절). GPU에 맡기고 프레임을 멈추지
// 않고 기다린다. GPU가 없거나 색 하나인 그림은 그 자리에서 CPU로 계산한다.
//
// 사용 예(프레임마다):
//   auto started = job.Start(node, 128, 128, evaluator, gpu, allocator, image, problem);
//   if (started && !job.IsWorking()) { ... image가 결과다 ... }
//   ... 다음 프레임: auto done = job.Poll(*gpu, image); if (done && done.Value()) { ... } ...
//
// 수명: Start에 준 gpu는 Poll이 끝을 알리거나 Cancel할 때까지 산다. UI 스레드 전용이다.
class TextureImageJob final {
public:
    // node의 첫 출력을 계산한다. 앞에서 시킨 것은 그만둔다. IsWorking이면 결과는 Poll이 준다. 오류:
    // TextureGraphEvaluator::Evaluate와 같다.
    Result<void> Start(Guid node, uint32 width, uint32 height,
                       texturegraph::TextureGraphEvaluator& evaluator,
                       texturegraph::TextureGraphGpuQueue* gpu, Allocator& allocator,
                       texturegraph::TextureImage& out,
                       texturegraph::TextureGraphProblem& problem) noexcept;

    // 시킨 계산이 끝났으면 out에 쓰고 참이다. 오류: GPU 계산의 실패. 그러면 다음 Start는 CPU로
    // 한다.
    Result<bool> Poll(texturegraph::TextureGraphGpuQueue& gpu,
                      texturegraph::TextureImage& out) noexcept;

    void Cancel(texturegraph::TextureGraphGpuQueue* gpu) noexcept;
    // 다음 Start가 GPU를 쓰지 않게 한다(그림을 보이지 못했을 때).
    void UseCpuNext() noexcept {
        usesCpu_ = true;
    }

    bool IsWorking() const noexcept {
        return ticket_ != 0;
    }

private:
    // GPU 큐의 번호다(0이면 없다).
    uint64 ticket_ = 0;
    bool usesCpu_ = false;
};

} // namespace rocks::editor
