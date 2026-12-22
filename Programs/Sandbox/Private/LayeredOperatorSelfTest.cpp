#include "EngineShaderComputeProbes.h"
#include "SandboxShaders.h"

#include <Core/Math/MathUtility.h>

// 다층 표면 연산 트리 probe의 CPU 쪽이다(Docs/Design/LayeredSurface 8.5절 LS2b). 기대값은 식을
// 옮기지 않고, 위층과 아래층이 덮거나 덮지 않는 네 조각의 빛을 하나씩 더해 미리 푼 값이다.
namespace sandbox::engine_shaders {

namespace {

using namespace rocks;
using namespace rocks::graphics;

constexpr uint32 OperatorRecordWords = 4;
// GLES mediump가 아닌 highp에서 pow·exp를 거친 값의 허용 오차다.
constexpr float OperatorTolerance = 2.0e-4f;

constexpr float ExpectedOperators[][OperatorRecordWords] = {
    {0.3678794f, 0.1353353f, 0.0183156f, 1.0000000f},
    {0.3678794f, 0.1353353f, 0.0183156f, 0.2781801f},
    {0.2115595f, 0.0621631f, 0.0053670f, 0.5000000f},
    {0.3678794f, 0.1353353f, 0.0183156f, 0.1390901f},
    {0.0000000f, 0.0000000f, 0.0000000f, 1.0000000f},
    {0.0000000f, 0.0000000f, 0.0000000f, 0.8744722f},
    {0.0019793f, 0.0019793f, 0.0019793f, 1.0000000f},
    {0.0019793f, 0.0019793f, 0.0019793f, 0.2781801f},
    {0.8000000f, 0.4000000f, 0.0000000f, 0.2500000f},
    {0.6000000f, 0.2000000f, 1.0000000f, 0.1500000f},
    {0.5520000f, 0.5200000f, 0.1000000f, 0.6250000f},
    {0.4880000f, 0.3120000f, 0.6000000f, 0.4000000f},
    {0.7142857f, 0.4857143f, 0.0714286f, 0.4375000f},
    {0.5714286f, 0.2857143f, 0.8571429f, 0.2500000f},
    {0.6000000f, 0.6000000f, 0.1666667f, 0.7500000f},
    {0.5333333f, 0.4000000f, 0.6666667f, 0.2000000f},
    {0.5000000f, 0.7000000f, 0.2500000f, 1.0000000f},
    {0.5000000f, 0.5000000f, 0.5000000f, 0.2000000f},
    {0.0000000f, 0.0000000f, 0.0000000f, 0.0000000f},
    {0.0000000f, 0.0000000f, 0.0000000f, 0.0000000f},
    {0.7200000f, 0.7000000f, 0.4375000f, 1.0000000f},
    {0.4880000f, 0.3120000f, 0.6000000f, 0.6250000f},
    {0.3750000f, 0.5262578f, 0.0000000f, 0.0000000f},
    {0.4500000f, 0.3500000f, 0.2500000f, 0.5000000f},
    {0.6000000f, 0.2000000f, 1.0000000f, 0.5000000f},
    {0.2500000f, 0.5000000f, 0.0000000f, 0.0000000f},
    {0.4500000f, 0.3500000f, 0.2500000f, 0.5000000f},
    {0.6000000f, 0.2000000f, 1.0000000f, 0.5000000f},
    {0.2500000f, 0.5000000f, 0.0000000f, 0.0000000f},
    {0.7200000f, 0.7000000f, 0.4375000f, 1.0000000f},
    {0.4880000f, 0.3120000f, 0.6000000f, 0.6250000f},
    {0.3750000f, 0.5000000f, 0.0000000f, 0.0000000f},
};

constexpr uint32 OperatorRecords =
    static_cast<uint32>(sizeof(ExpectedOperators) / sizeof(ExpectedOperators[0]));

// 이어진 기록 묶음의 이름과 끝(그 다음 기록 번호)이다.
struct OperatorGroup {
    const char* name;
    uint32 end;
};

constexpr OperatorGroup OperatorGroups[] = {
    {"slab transmission", 8},
    {"weight", 10},
    {"vertical", 12},
    {"horizontal", 14},
    {"add", 18},
    {"empty vertical", 20},
    {"placement below two layers", 23},
    {"placement weights", 29},
    {"placement below grouped layers", OperatorRecords},
};

void CheckOperatorRecords(ProbeContext& context, const Array<uint32>& words) noexcept {
    uint32 record = 0;
    for (const OperatorGroup& group : OperatorGroups) {
        float worst = 0.0f;
        uint32 worstRecord = record;
        for (; record < group.end; ++record) {
            for (uint32 lane = 0; lane < OperatorRecordWords; ++lane) {
                const usize word = static_cast<usize>(record) * OperatorRecordWords + lane;
                const float value = BitsToFloat(words[word]);
                const float error = math::Abs(value - ExpectedOperators[record][lane]);
                // NaN도 가장 큰 오차로 센다.
                if (!(error <= worst)) {
                    worst = error;
                    worstRecord = record;
                }
            }
        }

        char label[96];
        char detail[128];
        snprintf(label, sizeof(label), "LayeredSurface.Operators %s", group.name);
        snprintf(detail, sizeof(detail), "worst error %.6f in record %u (limit %.6f)",
                 static_cast<double>(worst), worstRecord, static_cast<double>(OperatorTolerance));
        ReportProbe(context, label, worst <= OperatorTolerance, detail);
    }
}

} // namespace

void RunLayeredOperatorProbes(ProbeContext& context, Device& device) noexcept {
    auto pipeline = ComputePipeline(device, shaders::LayeredOperatorProbe, 0, "ProbeRecords");
    if (!pipeline) {
        ReportProbe(context, "LayeredSurface.Operators", false, "pipeline creation failed");
        PrintDeviceError(device);
        return;
    }

    constexpr uint32 RecordBytes = OperatorRecordWords * sizeof(uint32);
    StorageBuffer records;
    Array<uint32> words(context.allocator);
    bool ok = CreateStorage(device, context.allocator, OperatorRecords * RecordBytes, RecordBytes,
                            false, records);
    auto frame = ok ? device.BeginPass(PassDesc{})
                    : Result<CommandContext*>::Failure(ErrorCode::OutOfMemory);
    if (frame) {
        ProbeConstants constants;
        constants.parameters.x = 1.0f;
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline.Value());
        commands.SetWritableBufferView(0, records.view);
        ok = commands.SetDrawConstants(ConstantBytes(constants)).IsOk();
        commands.Dispatch(1);
        ok = device.EndFrame().IsOk() && ok &&
             ReadWords(device, records.buffer, words,
                       static_cast<usize>(OperatorRecords) * OperatorRecordWords);
    } else {
        ok = false;
    }

    Release(device, records);
    device.Retire(pipeline.Value());
    if (!ok) {
        ReportProbe(context, "LayeredSurface.Operators", false, "dispatch or readback failed");
        PrintDeviceError(device);
        return;
    }

    CheckOperatorRecords(context, words);
}

} // namespace sandbox::engine_shaders
