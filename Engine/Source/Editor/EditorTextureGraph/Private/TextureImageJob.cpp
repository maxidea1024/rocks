#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureImageJob.h"

#include <Core/Move.h>
#include <TextureGraphGpu/TextureGraphGpuQueue.h>
#include <TextureGraphTools/TextureGraphProgram.h>

namespace rocks::editor {

Result<void> TextureImageJob::Start(Guid node, uint32 width, uint32 height,
                                    texturegraph::TextureGraphEvaluator& evaluator,
                                    texturegraph::TextureGraphGpuQueue* gpu, Allocator& allocator,
                                    texturegraph::TextureImage& out,
                                    texturegraph::TextureGraphProblem& problem) noexcept {
    Cancel(gpu);
    const bool usesCpu = gpu == nullptr || usesCpu_ || !gpu->IsSupported();
    // 까닭이 잠깐일 수 있어(셰이더 준비 중) 다음 그림은 다시 GPU에 맡긴다.
    usesCpu_ = false;
    if (usesCpu) {
        return evaluator.Evaluate(node, 0, width, height, out, problem);
    }

    texturegraph::TextureGraphProgram program(allocator);
    auto recorded = evaluator.Record(node, 0, width, height, program, problem);
    if (!recorded) {
        return recorded;
    }

    if (program.IsConstant()) {
        return out.TrySetConstant(program.color);
    }

    auto submitted = gpu->Submit(Move(program));
    if (submitted) {
        ticket_ = submitted.Value();
        return Result<void>::Success();
    }

    return evaluator.Evaluate(node, 0, width, height, out, problem);
}

Result<bool> TextureImageJob::Poll(texturegraph::TextureGraphGpuQueue& gpu,
                                   texturegraph::TextureImage& out) noexcept {
    if (ticket_ == 0) {
        return Result<bool>::Success(false);
    }

    auto polled = gpu.Poll(ticket_, out);
    if (polled && !polled.Value()) {
        return polled;
    }

    ticket_ = 0;
    usesCpu_ = !polled;
    return polled;
}

void TextureImageJob::Cancel(texturegraph::TextureGraphGpuQueue* gpu) noexcept {
    if (ticket_ != 0 && gpu != nullptr) {
        gpu->Cancel(ticket_);
    }

    ticket_ = 0;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
