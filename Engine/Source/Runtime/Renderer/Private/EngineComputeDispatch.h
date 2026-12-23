#pragma once

#include <Base/Types.h>
#include <Base/TypeTraits.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>

// 장면 자원을 만드는 엔진 CS의 기록이다: 올리는 raw 버퍼와, 파라미터 묶음·root 상수로 부르는
// dispatch 하나. sparse volume texture와 거리장이 쓴다.
//
// 사용 예:
//   auto data = engine_compute::UploadRawBuffer(graph, bytes, "Upload");
//   auto* parameters = graph.AllocateParameters<UploadParameters>();
//   parameters->data.view = data.Value();
//   return engine_compute::AddDispatch(graph, cache, shaders, entry, *map, names, parameters,
//                                      constants, GraphTextureView{}, groups, passName);
namespace rocks::render::engine_compute {

// root 상수가 없는 CS의 상수 자리다.
struct NoConstants {};

// raw 읽기 버퍼를 만들어 올린다(빈 데이터는 0 word 하나 — 버퍼 크기는 0일 수 없다).
Result<GraphBufferView> UploadRawBuffer(RenderGraph& graph, Span<const uint8> bytes,
                                        const char* name) noexcept;

// raw 쓰기 view들을 value로 채운다(view마다 원소 범위 전체). name은 오류에 쓰는 이름이다.
Result<void> AddRawClear(RenderGraph& graph, Span<const GraphBufferView> targets, uint32 value,
                         TraceScopeName& name, const char* what) noexcept;

template <typename T>
Span<const uint8> BytesOf(Span<const T> values) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                             values.Size() * sizeof(T));
}

// 간접 dispatch의 인자(buffer[offset]의 DispatchIndirectArguments)다.
struct IndirectGroups {
    GraphBuffer buffer;
    uint64 offset = 0;
};

template <typename Parameters, typename Constants>
struct DispatchRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const Parameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    Constants constants{};
    GraphTextureView target;
    ComputeGroupCount groups;
    // 비어 있지 않으면 groups 대신 쓴다.
    IndirectGroups indirect;
    uint32* failures = nullptr;
};

// 엔진 CS 하나를 넣는다. target은 파라미터가 묶지 않는 쓰기 텍스처 slot 0이다(없으면 null).
// indirect가 비어 있지 않으면 groups 대신 그 인자로 부른다. 파이프라인을 만들지 못하면 Log Error와
// 그 오류다.
template <typename Parameters, typename Constants>
Result<void> AddDispatch(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, uint32 entry,
                         const ShaderResourceMap& resourceMap,
                         const graphics::PipelineBindingNames& names, const Parameters* parameters,
                         const Constants& constants, GraphTextureView target,
                         ComputeGroupCount groups, TraceScopeName& name,
                         const IndirectGroups& indirect = {}) noexcept {
    constexpr bool HasConstants = !IsSameV<Constants, NoConstants>;
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry;
    request.state.bindings = names;
    if constexpr (HasConstants) {
        request.state.drawConstantBytes = sizeof(Constants);
    }

    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer compute pipeline {Entry} could not be created: {Error}",
                   entry, ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(accesses, GraphPassKind::Compute,
                                                  shader::ShaderParameterLayoutOf<Parameters>(),
                                                  parameters, &resourceMap);
        !collected) {
        return collected;
    }

    if (!target.IsNull()) {
        accesses.TextureView(target, graphics::ResourceAccess::UavCompute);
    }

    if (!indirect.buffer.IsNull()) {
        accesses.Buffer(indirect.buffer, graphics::ResourceAccess::IndirectArgs);
    }

    DispatchRecord<Parameters, Constants> record;
    record.resourceMap = &resourceMap;
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants = constants;
    record.target = target;
    record.groups = groups;
    record.indirect = indirect;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            bool bound = pass.SetParameters(*record.resourceMap, record.parameters).IsOk();
            if constexpr (HasConstants) {
                bound =
                    bound &&
                    commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
            }

            if (!bound) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 내용은 정의되지 않는다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer compute pass could not bind its resources; "
                                            "the contents it writes are undefined");
                }

                return;
            }

            if (!record.target.IsNull()) {
                commands.SetWritableTexture(0, pass.View(record.target));
            }

            if (!record.indirect.buffer.IsNull()) {
                commands.DispatchIndirect(pass.Buffer(record.indirect.buffer),
                                          record.indirect.offset);
                return;
            }

            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render::engine_compute
