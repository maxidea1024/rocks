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
#include <RenderBase/ComputePipelineState.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 장면 자원을 만드는 엔진 CS의 기록이다: 올리는 raw 버퍼와, 파라미터 묶음·root 상수로 부르는
// dispatch 하나. sparse volume texture와 거리장이 쓴다.
//
// 사용 예:
//   auto data = engine_compute::UploadRawBuffer(graph, bytes, "Upload");
//   auto* parameters = graph.AllocateParameters<UploadParameters>();
//   parameters->data.view = data.Value();
//   return engine_compute::AddDispatch(graph, cache, shaders, entry, *map, parameters, constants,
//                                      groups, passName);
namespace rocks::render::engine_compute {

// root 상수가 없는 CS의 상수 자리다.
struct NoConstants {};

// raw 읽기 버퍼를 만들어 올린다(빈 데이터는 0 word 하나 — 버퍼 크기는 0일 수 없다).
ROCKS_RENDERER_API Result<GraphBufferView>
UploadRawBuffer(RenderGraph& graph, Span<const uint8> bytes, const char* name) noexcept;

// float4 표를 만들어 올리고 셰이더가 Buffer<float4>로 읽는 view를 낸다. values는 비어 있지 않다.
Result<GraphBufferView> UploadFloat4Table(RenderGraph& graph,
                                          Span<const shader::ShaderFloat4> values,
                                          const char* name) noexcept;

// raw 쓰기 view들을 value로 채운다(view마다 원소 범위 전체). name은 오류에 쓰는 이름이다.
Result<void> AddRawClear(RenderGraph& graph, Span<const GraphBufferView> targets, uint32 value,
                         TraceScopeName& name, const char* what) noexcept;

// 셰이더가 읽는 root 상수를 pass가 보내는가다. 파이프라인은 셰이더만 보고 만들므로 장치는 이것을
// 알아채지 못한다. 보내지 않으면 앞 pass가 남긴 값을 읽는다. sentBytes는 보내는 크기이고, 보내지
// 않으면 0이다. 셰이더가 상수를 읽지 않으면 얼마를 보내도
// 된다(ShaderResourceMap::SetDrawConstants가 건너뛴다). 오류는 로그에 적는다: InvalidArgument.
ROCKS_RENDERER_API Result<void> CheckRootConstants(const ShaderSet& shaders, uint32 entry,
                                                   const ShaderResourceMap& resourceMap,
                                                   uint32 sentBytes) noexcept;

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

// 파라미터가 묶지 않는 쓰기 텍스처다. 셰이더의 그 이름에 묶는다.
struct WritableTarget {
    GraphTextureView view;
    StringView name;
};

template <typename Parameters, typename Constants>
struct DispatchRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const Parameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    Constants constants{};
    GraphTextureView target;
    uint32 targetSlot = 0;
    ComputeGroupCount groups;
    // 비어 있지 않으면 groups 대신 쓴다.
    IndirectGroups indirect;
    uint32* failures = nullptr;
};

// 아래 두 함수가 함께 쓴다: 파이프라인을 만들고 자원 접근을 accesses에 적는다.
template <typename Parameters, typename Constants>
Result<DispatchRecord<Parameters, Constants>>
PrepareDispatch(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, uint32 entry,
                const ShaderResourceMap& resourceMap, const Parameters* parameters,
                const Constants& constants, ComputeGroupCount groups,
                const IndirectGroups& indirect, GraphPassAccesses& accesses) noexcept {
    using Record = DispatchRecord<Parameters, Constants>;
    using Out = Result<Record>;
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry;
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer compute pipeline {Entry} could not be created: {Error}",
                   entry, ErrorCodeName(pipeline.Error()));
        return Out::Failure(pipeline.Error());
    }

    uint32 constantBytes = 0;
    if constexpr (!IsSameV<Constants, NoConstants>) {
        constantBytes = sizeof(Constants);
    }

    if (auto checked = CheckRootConstants(shaders, entry, resourceMap, constantBytes); !checked) {
        return Out::Failure(checked.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    if (auto collected = CollectGraphPassAccesses(accesses, GraphPassKind::Compute,
                                                  shader::ShaderParameterLayoutOf<Parameters>(),
                                                  parameters, &resourceMap);
        !collected) {
        return Out::Failure(collected.Error());
    }

    if (!indirect.buffer.IsNull()) {
        accesses.Buffer(indirect.buffer, graphics::ResourceAccess::IndirectArgs);
    }

    Record record;
    record.resourceMap = &resourceMap;
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants = constants;
    record.groups = groups;
    record.indirect = indirect;
    record.failures = failures.Value();
    return Out::Success(record);
}

// 파이프라인을 고른 뒤 자원과 상수를 묶고 부른다. shared는 공유 상수를 묶은 결과다.
template <typename Parameters, typename Constants>
void ExecuteDispatch(GraphPassContext& pass, const DispatchRecord<Parameters, Constants>& record,
                     bool shared) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    bool bound = shared && pass.SetParameters(*record.resourceMap, record.parameters).IsOk();
    if constexpr (!IsSameV<Constants, NoConstants>) {
        bound =
            bound && record.resourceMap
                         ->SetDrawConstants(commands, graphics::DrawConstantBytes(record.constants))
                         .IsOk();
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
        commands.SetWritableTexture(record.targetSlot, pass.View(record.target));
    }

    if (!record.indirect.buffer.IsNull()) {
        commands.DispatchIndirect(pass.Buffer(record.indirect.buffer), record.indirect.offset);
        return;
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
}

// 엔진 CS 하나를 넣는다. indirect가 비어 있지 않으면 groups 대신 그 인자로 부른다. target은
// 파라미터가 묶지 않는 쓰기 텍스처다(없으면 빈 것). 파이프라인을 만들지 못하거나, 셰이더가 읽는
// 상수의 크기가 Constants와 다르거나, 셰이더에 target의 이름이 없으면 오류다.
template <typename Parameters, typename Constants>
Result<void> AddDispatch(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, uint32 entry,
                         const ShaderResourceMap& resourceMap, const Parameters* parameters,
                         const Constants& constants, ComputeGroupCount groups, TraceScopeName& name,
                         const IndirectGroups& indirect = {},
                         const WritableTarget& target = {}) noexcept {
    GraphPassAccesses accesses(graph);
    auto prepared = PrepareDispatch(graph, cache, shaders, entry, resourceMap, parameters,
                                    constants, groups, indirect, accesses);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    DispatchRecord<Parameters, Constants> record = prepared.Value();
    if (!target.view.IsNull()) {
        const auto slot = FindWritableSlot(*shaders.BindingLayout(entry), target.name);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        accesses.TextureView(target.view, graphics::ResourceAccess::UavCompute);
        record.target = target.view;
        record.targetSlot = slot.Value();
    }

    auto added = graph.AddPass(name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
                               [record](GraphPassContext& pass) noexcept {
                                   pass.Commands().SetPipeline(record.pipeline);
                                   ExecuteDispatch(pass, record, true);
                               });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// 공유 상수(View 등)도 읽는 엔진 CS 하나를 넣는다. slotMap은 그 CS의 것이고 bindings에 필요한
// 상수가 모두 묶여 있어야 한다. failures가 있으면 묶지 못해 건너뛴 수를 거기에 더한다(그래프를
// 실행할 때까지 살아 있어야 한다). 나머지는 AddDispatch와 같다.
template <typename Parameters, typename Constants>
Result<void> AddSharedDispatch(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                               uint32 entry, const ShaderResourceMap& resourceMap,
                               const Parameters* parameters, const Constants& constants,
                               const SharedConstantBindings& bindings,
                               const SharedConstantSlotMap& slotMap, ComputeGroupCount groups,
                               TraceScopeName& name, const IndirectGroups& indirect = {},
                               uint32* failures = nullptr) noexcept {
    GraphPassAccesses accesses(graph);
    auto prepared = PrepareDispatch(graph, cache, shaders, entry, resourceMap, parameters,
                                    constants, groups, indirect, accesses);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    DispatchRecord<Parameters, Constants> record = prepared.Value();
    record.failures = failures != nullptr ? failures : record.failures;
    auto added = graph.AddPass(name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
                               [record, bindings, slotMap](GraphPassContext& pass) noexcept {
                                   pass.Commands().SetPipeline(record.pipeline);
                                   ExecuteDispatch(pass, record,
                                                   bindings.Apply(pass.Commands(), slotMap).IsOk());
                               });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render::engine_compute
