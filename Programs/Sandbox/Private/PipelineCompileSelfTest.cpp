#include "PipelineCompileSelfTest.h"
#include "SandboxShaders.h"

#include <Platform/Thread.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <stdio.h>

// 본문은 rocks 안 이름 공간에 둔다(유니티 묶음 모호성 — PixelStorageSelfTest.cpp와 같다).
namespace rocks::pipeline_compile_self_test {

namespace {

constexpr usize ThreadCount = 4;
constexpr usize TypeCount = 3;
constexpr usize FormatCount = 4;
constexpr usize RequestCount = TypeCount * FormatCount;

using PipelineResult = Result<graphics::PipelineHandle>;

// 스레드 하나의 일이다. cache가 null이면 장치에서 바로 만든다.
struct CompileWorker {
    graphics::Device* device = nullptr;
    render::PipelineCache* cache = nullptr;
    Span<const render::GraphicsPipelineRequest> requests;
    // 이 스레드가 처음 청하는 요청의 번호다.
    usize first = 0;
    graphics::PipelineHandle made[RequestCount];
    ErrorCode error = ErrorCode::None;

    PipelineResult Make(const render::GraphicsPipelineRequest& request) noexcept {
        if (cache != nullptr) {
            return cache->FindOrCreate(request);
        }

        auto vertex = request.set->DeviceShader(request.vertexEntry);
        auto pixel = request.set->DeviceShader(request.pixelEntry);
        if (!vertex || !pixel) {
            return PipelineResult::Failure(!vertex ? vertex.Error() : pixel.Error());
        }

        graphics::PipelineDesc desc = request.state;
        desc.vertexShader = vertex.Value();
        desc.pixelShader = pixel.Value();
        return device->CreatePipeline(desc);
    }

    static void Run(void* context) noexcept {
        CompileWorker& self = *static_cast<CompileWorker*>(context);
        for (usize step = 0; step < self.requests.Size(); ++step) {
            const usize index = (self.first + step) % self.requests.Size();
            auto made = self.Make(self.requests[index]);
            if (!made) {
                self.error = made.Error();
                return;
            }

            self.made[index] = made.Value();
        }
    }
};

bool BuildRequests(render::ShaderSet& set,
                   render::GraphicsPipelineRequest (&requests)[RequestCount]) noexcept {
    const uint64 types[TypeCount] = {render::CopyTexturePixelType.hash,
                                     render::TonemapPixelType.hash,
                                     render::TextureInspector2DPixelType.hash};
    const graphics::PixelFormat formats[FormatCount] = {
        graphics::PixelFormat::RGBA8Unorm, graphics::PixelFormat::RGBA16Float,
        graphics::PixelFormat::R8Unorm, graphics::PixelFormat::RGB10A2Unorm};
    for (usize index = 0; index < RequestCount; ++index) {
        auto entry = set.FindEntry(types[index / FormatCount]);
        if (!entry) {
            return false;
        }

        auto request =
            render::FullscreenPipelineRequest(set, entry.Value(), formats[index % FormatCount]);
        if (!request) {
            return false;
        }

        // 상수를 읽는 셰이더(tone map, 텍스처 보기)는 그 크기를 적어야 장치가 받는다.
        request.Value().state.drawConstantBytes =
            set.BindingLayout(entry.Value())->rootConstantBytes;
        requests[index] = request.Value();
    }

    return true;
}

// 모든 스레드에게 일을 시키고 끝나기를 기다린다. 하나라도 실패하면 거짓이다.
bool RunWorkers(CompileWorker (&workers)[ThreadCount], bool concurrent) noexcept {
    platform::Thread threads[ThreadCount];
    bool started = true;
    for (usize index = 1; concurrent && index < ThreadCount; ++index) {
        started = started && threads[index].Start(&CompileWorker::Run, &workers[index]) ==
                                 platform::ThreadStatus::Success;
    }

    CompileWorker::Run(&workers[0]);
    for (platform::Thread& thread : threads) {
        if (thread.IsJoinable()) {
            (void)thread.Join();
        }
    }

    for (const CompileWorker& worker : workers) {
        if (worker.error != ErrorCode::None) {
            printf("    pipeline request failed: %s\n", ErrorCodeName(worker.error));
            started = false;
        }
    }

    return started;
}

uint32 Report(const char* name, bool passed, const char* what) noexcept {
    printf("  [%s] %s pipeline compile: %s\n", passed ? "PASS" : "FAIL", name, what);
    return passed ? 0 : 1;
}

} // namespace

uint32 Run(const char* name, graphics::Device& device, Allocator& allocator) noexcept {
    render::ShaderSet* set = sandbox::shaders::ActiveSet();
    render::GraphicsPipelineRequest requests[RequestCount];
    if (set == nullptr || !BuildRequests(*set, requests)) {
        return Report(name, false, "the engine shaders for the requests exist");
    }

    const bool concurrent = device.Info().concurrentResourceCreation;
    const usize active = concurrent ? ThreadCount : 1;
    uint32 failures = 0;
    {
        render::PipelineCache cache(allocator, device);
        CompileWorker workers[ThreadCount];
        for (usize index = 0; index < ThreadCount; ++index) {
            workers[index].device = &device;
            workers[index].cache = &cache;
            workers[index].requests = requests;
            workers[index].first = index * (RequestCount / ThreadCount);
        }

        bool same = RunWorkers(workers, concurrent);
        for (usize worker = 1; worker < active; ++worker) {
            for (usize index = 0; index < RequestCount; ++index) {
                same = same && workers[worker].made[index] == workers[0].made[index];
            }
        }

        failures += Report(name, same, "threads share the cached pipelines");
        failures += Report(name,
                           cache.Misses() == RequestCount && cache.Size() == RequestCount &&
                               cache.Hits() == (active - 1) * RequestCount,
                           "each cached pipeline is made once");
        cache.Clear();
    }

    CompileWorker workers[ThreadCount];
    for (CompileWorker& worker : workers) {
        worker.device = &device;
        worker.requests = requests;
    }

    bool distinct = RunWorkers(workers, concurrent);
    for (usize index = 0; index < active * RequestCount; ++index) {
        const graphics::PipelineHandle handle =
            workers[index / RequestCount].made[index % RequestCount];
        distinct = distinct && !handle.IsNull();
        for (usize other = 0; other < index; ++other) {
            distinct =
                distinct && !(workers[other / RequestCount].made[other % RequestCount] == handle);
        }
    }

    failures += Report(name, distinct, "threads make the same pipelines on the device");
    for (usize index = 0; index < active * RequestCount; ++index) {
        const graphics::PipelineHandle handle =
            workers[index / RequestCount].made[index % RequestCount];
        if (!handle.IsNull()) {
            device.Retire(handle);
        }
    }

    return failures;
}

} // namespace rocks::pipeline_compile_self_test

namespace sandbox {

rocks::uint32 RunPipelineCompileChecks(const char* name, rocks::graphics::Device& device,
                                       rocks::Allocator& allocator) noexcept {
    return rocks::pipeline_compile_self_test::Run(name, device, allocator);
}

} // namespace sandbox
