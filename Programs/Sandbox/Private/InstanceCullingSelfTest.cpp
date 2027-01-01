#include "InstanceCullingSelfTest.h"

#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Memory/FrameArena.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/LightGridGpu.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Base/InitializerList.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s instance culling: %s\n", backendName, what);
    }
}

// 합성 장면(27.8절): InstanceIndices 앞에 다른 view 항목 20개를 두어 view 범위가 0이 아닌 위치에서
// 시작하고, 범위 안 묶음은 depth 묶음 여섯(130은 scan 그룹 128을 넘는다)과 최종 묶음 넷이다.
// 입자처럼 항목 하나가 여러 인스턴스를 대신하는 묶음과 표지를 읽지 않는 묶음(27.10절)도 있다. 후보
// 50개의 표지는 홀수 1(1차 보임), 3의 배수인 짝수 2(2차 보임), 나머지 0이다.
constexpr uint32 OtherEntries = 20;
constexpr uint32 CandidateCount = 50;
struct SyntheticBatch {
    uint32 count;
    uint32 group;
    // 그 묶음 그리기의 section 수다(간접 인자 위치 — 27.7절).
    uint32 sections;
    // 뽑힌 항목 하나가 그리는 인스턴스 수다.
    uint32 instancesPerEntry = 1;
};
constexpr uint32 AlwaysFinalGroup =
    render::InstanceCandidateFinalGroup | render::InstanceCandidateAlwaysSelected;
constexpr SyntheticBatch Batches[] = {{1, render::InstanceCandidateDepthGroup, 1},
                                      {5, render::InstanceCandidateDepthGroup, 2},
                                      {130, render::InstanceCandidateDepthGroup, 1},
                                      {44, render::InstanceCandidateDepthGroup, 3},
                                      {120, render::InstanceCandidateFinalGroup, 2},
                                      {0, render::InstanceCandidateFinalGroup, 1},
                                      {1, render::InstanceCandidateDepthGroup, 1, 1000},
                                      {1, render::InstanceCandidateDepthGroup, 1, 7},
                                      {3, render::InstanceCandidateFinalGroup, 1, 250},
                                      {6, AlwaysFinalGroup, 2, 3}};
constexpr uint32 BatchCount = sizeof(Batches) / sizeof(Batches[0]);
constexpr uint32 IndexBase = 10000;

uint32 FlagOf(uint32 candidate) noexcept {
    return candidate % 2 == 1 ? 1u : candidate % 3 == 0 ? 2u : 0u;
}

uint32 CandidateOf(uint32 entry) noexcept {
    return (entry * 7u + 3u) % CandidateCount;
}

// 단계의 마스크로 뽑히는 항목인가다.
bool IsSelected(const SyntheticBatch& batch, uint32 entry, uint32 mask) noexcept {
    return (batch.group & render::InstanceCandidateAlwaysSelected) != 0 ||
           (FlagOf(CandidateOf(entry)) & mask) != 0;
}

// 단계(마스크, 묶음 비트) 하나의 CPU 기대와 GPU 결과를 대조한다.
struct Stage {
    const char* label;
    uint32 mask;
    uint32 group;
};

} // namespace

uint32 RunInstanceCullingChecks(const char* name, graphics::Device& device,
                                Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    render::InstanceCullingPipelines pipelines;
    render::LightGridPipelines scan;
    if (!render::PrepareInstanceCullingPipelines(*set, cache, pipelines) ||
        !render::PrepareLightGridPipelines(*set, cache, scan)) {
        Check(false, "the instance culling and scan pipelines are created");
        return failures;
    }

    // CPU 목록: 앞의 다른 view 항목, 그 뒤 이 view 묶음들이다.
    uint32 entryCount = 0;
    for (const SyntheticBatch& batch : Batches) {
        entryCount += batch.count;
    }

    const uint32 total = OtherEntries + entryCount;
    Array<uint32> indices(allocator);
    Array<uint32> candidates(allocator);
    Array<uint32> starts(allocator);
    Array<uint32> flags(allocator);
    Array<uint32> offsets(allocator);
    if (!indices.TryResize(total) || !candidates.TryResize(total) ||
        !starts.TryResize(entryCount) || !flags.TryResize(CandidateCount) ||
        !offsets.TryResize(BatchCount)) {
        Check(false, "the synthetic lists allocate");
        return failures;
    }

    for (uint32 entry = 0; entry < total; ++entry) {
        indices[entry] = IndexBase + entry;
        // 다른 view 항목은 묶음 비트 없음(간추리지 않음)이고 후보 번호는 범위 밖이다.
        candidates[entry] = entry < OtherEntries ? 0x0FFFFFFFu : CandidateOf(entry);
    }

    uint32 offset = OtherEntries;
    for (uint32 index = 0; index < BatchCount; ++index) {
        offsets[index] = offset;
        for (uint32 item = 0; item < Batches[index].count; ++item) {
            candidates[offset + item] |= Batches[index].group;
            starts[offset - OtherEntries + item] = offset;
        }

        offset += Batches[index].count;
    }

    for (uint32 candidate = 0; candidate < CandidateCount; ++candidate) {
        flags[candidate] = FlagOf(candidate);
    }

    const Stage stages[] = {{"P1", 1u, render::InstanceCandidateDepthGroup},
                            {"P2", 2u, render::InstanceCandidateDepthGroup},
                            {"F", 3u, render::InstanceCandidateFinalGroup}};
    constexpr uint32 StageCount = sizeof(stages) / sizeof(stages[0]);
    render::RenderHandle listHandles[StageCount] = {};
    render::RenderHandle argsHandles[StageCount] = {};
    Array<uint32> templates[StageCount] = {Array<uint32>(allocator), Array<uint32>(allocator),
                                           Array<uint32>(allocator)};
    bool ok = true;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        auto indicesView = render::UploadUintBuffer(graph, indices.View(), "Indices");
        auto candidatesView = render::UploadUintBuffer(graph, candidates.View(), "Candidates");
        auto startsView = render::UploadUintBuffer(graph, starts.View(), "Starts");
        auto flagBuffer = render::CreateUintBuffer(graph, CandidateCount, "Flags");
        ok = indicesView && candidatesView && startsView && flagBuffer &&
             graph
                 .UploadBuffer(flagBuffer.Value().buffer,
                               Span<const uint8>(reinterpret_cast<const uint8*>(flags.Data()),
                                                 CandidateCount * sizeof(uint32)))
                 .IsOk();
        render::InstanceCullingInputs inputs;
        if (ok) {
            inputs.indices = indicesView.Value();
            inputs.entryCandidates = candidatesView.Value();
            inputs.entryBegin = OtherEntries;
            inputs.entryCount = entryCount;
            inputs.batchStarts = startsView.Value();
            inputs.candidateCount = CandidateCount;
            inputs.flags = flagBuffer.Value();
            inputs.totalIndices = total;
        }

        for (uint32 stage = 0; ok && stage < StageCount; ++stage) {
            // 그 단계 묶음의 그리기(section마다 template — indexCount, firstIndex, 시작, 항목 수,
            // 항목마다 인스턴스 수)다.
            for (uint32 index = 0; index < BatchCount; ++index) {
                if ((Batches[index].group & stages[stage].group) == 0) {
                    continue;
                }

                for (uint32 section = 0; section < Batches[index].sections; ++section) {
                    const uint32 values[] = {3u * (index + 1) + section, 10u * index + section,
                                             offsets[index], Batches[index].count,
                                             Batches[index].instancesPerEntry};
                    static_assert(sizeof(values) / sizeof(values[0]) ==
                                  render::IndirectArgsTemplateUints);
                    for (const uint32 value : values) {
                        ok = ok && templates[stage].TryPushBack(value).IsOk();
                    }
                }
            }

            auto list =
                render::AddInstanceListPasses(graph, pipelines, scan, inputs, stages[stage].mask,
                                              stages[stage].group, stages[stage].label);
            auto args = list ? render::AddIndirectArgsPass(graph, pipelines, inputs, list.Value(),
                                                           templates[stage].View())
                             : Result<render::GraphBuffer>::Failure(list.Error());
            ok = ok && list && args && !args.Value().IsNull();
            if (!ok) {
                break;
            }

            auto listHandle =
                graph.ExportBuffer(list.Value().list, graphics::ResourceAccess::SrvCompute);
            auto argsHandle =
                graph.ExportBuffer(args.Value(), graphics::ResourceAccess::IndirectArgs);
            ok = listHandle && argsHandle;
            listHandles[stage] = listHandle ? listHandle.Value() : render::RenderHandle{};
            argsHandles[stage] = argsHandle ? argsHandle.Value() : render::RenderHandle{};
        }

        Check(ok, "the synthetic selection, scan, write and argument passes are added");
        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the instance culling graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = ok && executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the instance culling frame");
    for (uint32 stage = 0; ok && stage < StageCount; ++stage) {
        Array<uint32> list(allocator);
        Array<uint32> args(allocator);
        const uint32 drawCount =
            static_cast<uint32>(templates[stage].Size() / render::IndirectArgsTemplateUints);
        auto listBuffer = handles.Buffer(listHandles[stage]);
        auto argsBuffer = handles.Buffer(argsHandles[stage]);
        const bool read = listBuffer && argsBuffer && list.TryResize(total) &&
                          args.TryResize(drawCount * render::IndirectArgsUints) &&
                          device
                              .ReadBuffer(listBuffer.Value(), 0,
                                          Span<uint8>(reinterpret_cast<uint8*>(list.Data()),
                                                      total * sizeof(uint32)))
                              .IsOk() &&
                          device
                              .ReadBuffer(argsBuffer.Value(), 0,
                                          Span<uint8>(reinterpret_cast<uint8*>(args.Data()),
                                                      args.Size() * sizeof(uint32)))
                              .IsOk();
        Check(read, "the compacted lists and arguments read back");
        if (!read) {
            break;
        }

        // CPU 기대: 묶음마다 선택된 항목을 CPU 순서로 묶음 시작부터, 인자는 section마다 같은
        // 수(선택 수 × 항목마다 인스턴스 수)다.
        uint32 listMismatches = 0;
        uint32 argsMismatches = 0;
        uint32 selectedTotal = 0;
        uint32 draw = 0;
        for (uint32 index = 0; index < BatchCount; ++index) {
            if ((Batches[index].group & stages[stage].group) == 0) {
                continue;
            }

            uint32 selected = 0;
            for (uint32 item = 0; item < Batches[index].count; ++item) {
                const uint32 entry = offsets[index] + item;
                if (!IsSelected(Batches[index], entry, stages[stage].mask)) {
                    continue;
                }

                listMismatches += list[offsets[index] + selected] == indices[entry] ? 0u : 1u;
                ++selected;
            }

            selectedTotal += selected;
            for (uint32 section = 0; section < Batches[index].sections; ++section, ++draw) {
                const uint32* value = &args[draw * render::IndirectArgsUints];
                const uint32 expected[] = {3u * (index + 1) + section,
                                           selected * Batches[index].instancesPerEntry,
                                           10u * index + section, 0u, 0u};
                for (uint32 field = 0; field < render::IndirectArgsUints; ++field) {
                    argsMismatches += value[field] == expected[field] ? 0u : 1u;
                }
            }
        }

        if (listMismatches != 0 || argsMismatches != 0 || selectedTotal == 0) {
            printf("    %s stage %s: %u list and %u argument mismatches, %u selected\n",
                   backendName, stages[stage].label, listMismatches, argsMismatches, selectedTotal);
        }

        Check(listMismatches == 0 && selectedTotal > 0,
              "the compacted list keeps the selected entries in CPU order at the batch offsets");
        Check(argsMismatches == 0,
              "the indirect arguments hold each batch selection count per draw section");
    }

    // 내보낸 handle을 회수한다(lane 없는 회수 경로 — GPU 완료 뒤 표에서 뺀다).
    Array<render::RenderHandle> removals(allocator);
    for (uint32 stage = 0; stage < StageCount; ++stage) {
        for (const render::RenderHandle handle : {listHandles[stage], argsHandles[stage]}) {
            if (handle.IsNull()) {
                continue;
            }

            auto begun = handles.BeginRetire(handle);
            if (begun) {
                render::ReleaseRetiredResource(device, handle, begun.Value());
                (void)removals.TryPushBack(handle);
            }
        }
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the instance culling cleanup");
    for (const render::RenderHandle handle : removals) {
        Check(handles.Remove(handle).IsOk(), "retired handles are removed after GPU completion");
    }

    Check(handles.Count() == 0, "the handle table is empty after the instance culling checks");

    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return failures;
}

} // namespace sandbox
