#pragma once

#include "EngineComputeDispatch.h"

#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>

// 파라미터 구조체 하나(와 root 상수)만 쓰는 compute pass 도우미다(공유 상수 slot 없음).
namespace rocks::render {

// root 상수가 없는 pass의 Constants다.
struct NoComputeRootConstants {};

// 셰이더 entry 하나로 groups를 dispatch하는 pass를 넣는다. parameters는 그래프가 만든 구조체,
// constants는 null이면 없다. 셰이더가 읽는 상수를 주지 않으면 InvalidArgument다. 묶기가 실패하면
// dispatch하지 않고 그래프마다 Error 한 번이다. what은 로그에 쓰는 정적 문자열이다. bindFailures를
// 주면 묶기 실패를 거기에 세고(atomic), 처음 0에서 오를 때만 Error를 남긴다. 그래프가 끝날 때까지
// 살아 있어야 한다. 오류: 그래프·파이프라인 오류.
template <typename Parameters, typename Constants = NoComputeRootConstants>
Result<void> AddComputeParametersPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      uint32 entry, const ShaderResourceMap& resourceMap,
                                      const Parameters* parameters, const Constants* constants,
                                      ComputeGroupCount groups, TraceScopeName& name,
                                      const char* what, uint32* bindFailures = nullptr) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry;
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer {Pass} pipeline could not be created: {Error}", what,
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    uint32 sentBytes = 0;
    if constexpr (!IsSameV<Constants, NoComputeRootConstants>) {
        sentBytes = constants != nullptr ? sizeof(Constants) : 0;
    }

    if (auto checked = engine_compute::CheckRootConstants(shaders, entry, resourceMap, sentBytes);
        !checked) {
        return checked;
    }

    if (bindFailures == nullptr) {
        auto counted = graph.Arena().TryNew<uint32>(0u);
        if (!counted) {
            return Result<void>::Failure(counted.Error());
        }

        bindFailures = counted.Value();
    }

    GraphPassAccesses accesses(graph);
    const char* reason = "";
    if (auto collected = CollectGraphPassAccesses(accesses, GraphPassKind::Compute,
                                                  shader::ShaderParameterLayoutOf<Parameters>(),
                                                  parameters, &resourceMap, &reason);
        !collected) {
        Log::Error(LogRenderer, "Renderer {Pass} parameters are not valid: {Reason}", what, reason);
        return collected;
    }

    struct Record {
        const ShaderResourceMap* resourceMap = nullptr;
        const Parameters* parameters = nullptr;
        graphics::PipelineHandle pipeline;
        Constants constants{};
        bool rootConstants = false;
        ComputeGroupCount groups;
        const char* what = "";
        uint32* failures = nullptr;
    };

    Record record;
    record.resourceMap = &resourceMap;
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.rootConstants = constants != nullptr;
    if (constants != nullptr) {
        record.constants = *constants;
    }

    record.groups = groups;
    record.what = what;
    record.failures = bindFailures;
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            bool bound = pass.SetParameters(*record.resourceMap, record.parameters).IsOk();
            // 상수가 없는 판은 빈 구조체라 상수 크기 규칙(16의 배수)을 지키지 못한다.
            if constexpr (!IsSameV<Constants, NoComputeRootConstants>) {
                if (bound && record.rootConstants) {
                    bound = record.resourceMap
                                ->SetDrawConstants(commands,
                                                   graphics::DrawConstantBytes(record.constants))
                                .IsOk();
                }
            }

            if (!bound) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer {Pass} could not bind its resources; the pass writes "
                               "nothing this frame",
                               record.what);
                }

                return;
            }

            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        });
    if (!added) {
        Log::Error(LogRenderer, "Renderer {Pass} pass could not be added: {Error}", what,
                   graph.LastError());
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks::render
