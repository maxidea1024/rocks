#include "EngineShaderComputeProbes.h"
#include "SandboxShaders.h"

#include <WorkDistributionProbeLayout.h>
#include <stdio.h>

using namespace rocks;
using namespace rocks::graphics;

// Common/WorkDistribution.rsh probe의 CPU 쪽이다(Docs/Design/Polyte 13.10절). 모든 일이 한 번씩,
// 줄의 차례대로 스레드에 하나씩 가는지 본다. 줄의 차례는 준 스레드의 번호, 그다음 그 안의 차례다.
namespace sandbox::engine_shaders {

namespace {

using engine_shader_probe::WorkProbeItemCount;

constexpr uint32 WorkProbeCells = WORK_PROBE_GROUPS * WORK_PROBE_LANES * WORK_PROBE_ITEMS;
constexpr uint32 WorkProbeWords =
    WorkProbeCells + WORK_PROBE_GROUPS + WORK_PROBE_GROUPS * WORK_PROBE_LANES;

bool RunWorkProbe(ProbeContext& context, Device& device, Array<uint32>& words) noexcept {
    auto pipeline = ComputePipeline(device, shaders::WorkDistributionProbe, 0, "WorkCells");
    if (!pipeline) {
        PrintDeviceError(device);
        return false;
    }

    StorageBuffer cells;
    bool ok = CreateStorage(device, context.allocator, WorkProbeWords * 4u, 4u, false, cells);
    auto frame = ok ? device.BeginPass(PassDesc{})
                    : Result<CommandContext*>::Failure(ErrorCode::OutOfMemory);
    if (frame) {
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline.Value());
        commands.SetWritableBufferView(0, cells.view);
        ok = commands.SetDrawConstants(ConstantBytes(ProbeConstants{})).IsOk();
        commands.Dispatch(WORK_PROBE_GROUPS);
        ok = device.EndFrame().IsOk() && ok &&
             ReadWords(device, cells.buffer, words, WorkProbeWords);
    } else {
        ok = false;
    }

    Release(device, cells);
    device.Retire(pipeline.Value());
    if (!ok) {
        PrintDeviceError(device);
    }

    return ok;
}

} // namespace

void RunWorkDistributionProbes(ProbeContext& context, Device& device) noexcept {
    const char* const label = "WorkDistribution.Items";
    if (!device.Caps().features.waveSize32) {
        ReportProbe(context, label, true, "skipped: the device cannot fix the wave size at 32");
        return;
    }

    Array<uint32> words(context.allocator);
    if (!RunWorkProbe(context, device, words) || words.Size() < WorkProbeWords) {
        ReportProbe(context, label, false, "dispatch or readback failed");
        return;
    }

    uint32 wrongCells = 0;
    uint32 wrongCalls = 0;
    uint32 checkedItems = 0;
    for (uint32 group = 0; group < WORK_PROBE_GROUPS; ++group) {
        uint32 items = 0;
        for (uint32 lane = 0; lane < WORK_PROBE_LANES; ++lane) {
            const uint32 count = WorkProbeItemCount(group, lane);
            for (uint32 item = 0; item < WORK_PROBE_ITEMS; ++item) {
                const uint32 cell = (group * WORK_PROBE_LANES + lane) * WORK_PROBE_ITEMS + item;
                // 줄의 n번째 일은 스레드 n mod 32가 한 번 한다.
                const uint32 expected =
                    item < count ? (((items + item) % WORK_PROBE_LANES) << 16) + 1u : 0u;
                if (words[cell] != expected && wrongCells == 0) {
                    printf("    first wrong item: group %u lane %u item %u gpu 0x%08x ref 0x%08x\n",
                           group, lane, item, words[cell], expected);
                }

                wrongCells += words[cell] != expected ? 1u : 0u;
            }

            items += count;
        }

        // 32개 스레드가 함께 도는 횟수다. 남는 스레드도 일이 없다고 표시한 채 부른다.
        const uint32 calls = (items + WORK_PROBE_LANES - 1u) / WORK_PROBE_LANES * WORK_PROBE_LANES;
        wrongCalls += words[WorkProbeCells + group] != calls ? 1u : 0u;
        checkedItems += items;
    }

    char detail[160];
    snprintf(detail, sizeof(detail), "%u items in %u groups: %u wrong cells, %u wrong call counts",
             checkedItems, static_cast<uint32>(WORK_PROBE_GROUPS), wrongCells, wrongCalls);
    ReportProbe(context, label, wrongCells == 0 && wrongCalls == 0, detail);

    // 그룹마다 웨이브가 하나이고 크기가 32인가다. 번호의 차례가 SV_GroupIndex와 같은지는 알리기만
    // 한다(WorkDistribution.rsh는 그 차례를 쓰지 않는다).
    uint32 wrongSizes = 0;
    uint32 repeatedLanes = 0;
    uint32 reordered = 0;
    for (uint32 group = 0; group < WORK_PROBE_GROUPS; ++group) {
        uint32 seen = 0;
        for (uint32 thread = 0; thread < WORK_PROBE_LANES; ++thread) {
            const uint32 word =
                words[WorkProbeCells + WORK_PROBE_GROUPS + group * WORK_PROBE_LANES + thread];
            const uint32 lane = word & 0xffffu;
            wrongSizes += word >> 16 != RequiredWaveSize ? 1u : 0u;
            reordered += lane != thread ? 1u : 0u;
            const uint32 bit = lane < WORK_PROBE_LANES ? 1u << lane : 0u;
            repeatedLanes += bit == 0 || (seen & bit) != 0 ? 1u : 0u;
            seen |= bit;
        }
    }

    snprintf(detail, sizeof(detail),
             "%u threads outside a 32-lane wave, %u repeated lanes, %u lanes differ from the group "
             "index",
             wrongSizes, repeatedLanes, reordered);
    ReportProbe(context, "WorkDistribution.Waves", wrongSizes == 0 && repeatedLanes == 0, detail);
}

} // namespace sandbox::engine_shaders
