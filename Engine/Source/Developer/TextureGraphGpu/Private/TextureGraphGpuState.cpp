#include "TextureGraphGpuState.h"

#include <Core/Move.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/RenderLane.h>

// 텍스처 그래프의 렌더 lane 작업이다(Docs/Design/TextureGraph.ko.md 6.4절).
namespace rocks::texturegraph {

namespace {

using Pending = TextureGraphGpuRunner::Pending;

Result<Pending> SubmitProgram(render::RenderLaneContext& context, TextureGraphGpuState& state,
                              const TextureGraphProgram& program) noexcept {
    using Submitted = Result<Pending>;
    render::RenderLaneProcessor* processor = context.Processor();
    render::EngineRenderResources* resources =
        processor != nullptr ? processor->EngineResources() : nullptr;
    render::ShaderSet* shaders = resources != nullptr ? resources->Shaders() : nullptr;
    if (shaders == nullptr) {
        return Submitted::Failure(ErrorCode::NotReady);
    }

    auto pipelines = resources->UtilityPipelines();
    if (!pipelines) {
        return Submitted::Failure(pipelines.Error());
    }

    if (!state.runner) {
        auto runner = UniquePtr<TextureGraphGpuRunner>::TryMake(state.allocator, state.allocator,
                                                                context.Device());
        if (!runner) {
            return Submitted::Failure(runner.Error());
        }

        state.runner = Move(runner.Value());
    }

    return state.runner->Submit(program, *shaders, *pipelines.Value());
}

// 받을 쪽이 없는 결과를 놓고, 읽기를 기다리는 at 뒤의 첫 칸을 준다. 없으면 거짓이다.
bool NextReading(TextureGraphGpuState& state, usize& at, uint64& id, Pending& pending) noexcept {
    const platform::LockGuard lock(state.gate);
    while (at < state.entries.Size()) {
        const TextureGraphGpuState::Entry& entry = state.entries[at];
        if (entry.phase != TextureGraphGpuState::Phase::Reading) {
            ++at;
            continue;
        }

        if (entry.cancelled) {
            state.runner->Cancel(entry.pending);
            (void)state.entries.TryRemoveAt(at);
            continue;
        }

        id = entry.id;
        pending = entry.pending;
        ++at;
        return true;
    }

    return false;
}

} // namespace

TextureGraphGpuState::Entry* TextureGraphGpuState::Find(uint64 id) noexcept {
    for (Entry& entry : entries) {
        if (entry.id == id) {
            return &entry;
        }
    }

    return nullptr;
}

void TextureGraphGpuState::Remove(uint64 id) noexcept {
    for (usize at = 0; at < entries.Size(); ++at) {
        if (entries[at].id == id) {
            (void)entries.TryRemoveAt(at);
            return;
        }
    }
}

void SubmitTextureGraphOnLane(render::RenderLaneContext& context,
                              TextureGraphGpuSubmitTask& task) noexcept {
    TextureGraphGpuState& state = *task.state;
    {
        const platform::LockGuard lock(state.gate);
        const TextureGraphGpuState::Entry* entry = state.Find(task.id);
        if (entry == nullptr || entry->cancelled) {
            state.Remove(task.id);
            return;
        }
    }

    auto submitted = SubmitProgram(context, state, task.program);
    const platform::LockGuard lock(state.gate);
    // 칸은 렌더 lane만 지우므로 아직 있다.
    TextureGraphGpuState::Entry& entry = *state.Find(task.id);
    if (submitted) {
        entry.phase = TextureGraphGpuState::Phase::Reading;
        entry.pending = submitted.Value();
        return;
    }

    entry.phase = TextureGraphGpuState::Phase::Failed;
    entry.error = submitted.Error();
    state.unsupported = state.unsupported || submitted.Error() == ErrorCode::Unsupported;
    if (entry.cancelled) {
        state.Remove(task.id);
    }
}

void CollectTextureGraphsOnLane(render::RenderLaneContext& context,
                                TextureGraphGpuStateTask& task) noexcept {
    TextureGraphGpuState& state = *task.state;
    {
        const platform::LockGuard lock(state.gate);
        state.collectPosted = false;
    }

    if (task.waits) {
        // 장치를 잃었으면 아래 읽기가 그 오류를 낸다.
        (void)context.Device().WaitIdle();
    }

    usize at = 0;
    uint64 id = 0;
    Pending pending;
    while (NextReading(state, at, id, pending)) {
        TextureImage image(state.allocator);
        auto read = state.runner->TryRead(pending, image);
        if (read && !read.Value()) {
            continue;
        }

        const platform::LockGuard lock(state.gate);
        TextureGraphGpuState::Entry& entry = *state.Find(id);
        entry.phase =
            read ? TextureGraphGpuState::Phase::Done : TextureGraphGpuState::Phase::Failed;
        entry.error = read ? ErrorCode::None : read.Error();
        entry.image = Move(image);
        if (entry.cancelled) {
            state.Remove(id);
            --at;
        }
    }
}

void CloseTextureGraphsOnLane(render::RenderLaneContext&, TextureGraphGpuStateTask& task) noexcept {
    TextureGraphGpuState& state = *task.state;
    const platform::LockGuard lock(state.gate);
    for (const TextureGraphGpuState::Entry& entry : state.entries) {
        if (entry.phase == TextureGraphGpuState::Phase::Reading) {
            state.runner->Cancel(entry.pending);
        }
    }

    state.entries.Clear();
    state.runner.Reset();
}

} // namespace rocks::texturegraph
