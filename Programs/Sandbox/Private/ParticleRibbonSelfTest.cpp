#include "EngineShaderComputeProbes.h"
#include "SandboxShaders.h"

#include <Shared/ParticleRibbonRecordLayout.h>

// ribbon 입자의 위치·축·법선·UV 식 probe의 CPU 쪽이다(Docs/Design/Renderer 53.13b절 5절 FU13b).
// 기준은 UE NiagaraRibbonVertexFactory.ush의 정의를 double로 따로 쓴 것이다.
namespace sandbox::engine_shaders {

namespace {

using namespace rocks;
using namespace rocks::graphics;
using namespace rocks::render;

constexpr uint32 RibbonCases = 4096;
constexpr uint32 RibbonGroupThreads = 64;
constexpr uint32 RibbonRecordsPerCase = 7;
constexpr uint32 RibbonWordsPerRecord = 4;
constexpr uint32 RibbonWordsPerCase = RibbonRecordsPerCase * RibbonWordsPerRecord;

double RibbonLength(const Double3& value) noexcept {
    return sqrt(Dot(value, value));
}

struct RibbonAxes {
    Double3 right;
    Double3 up;
    Double3 facing;
    // 정규화한 외적의 상대 오차 배율이다.
    double condition = 1.0;
};

RibbonAxes ExpectedAxes(uint32 c) noexcept {
    const Double3 direction = ProbeVector(c, 0, 0);
    const Double3 facing = ProbeVector(c, 3, 0);
    const double twist = static_cast<double>(ProbeSigned(c, 6, 2, 0));
    const Double3 cross = Cross(facing, direction);
    const double length = RibbonLength(cross);
    const Double3 side = Scale(cross, 1.0 / length);
    // CustomSide는 두 축을 바꾼다.
    const bool customSide = c % 3u == ParticleRibbonFacingCustomSide;
    const Double3 right = customSide ? Scale(facing, -1.0) : side;
    const Double3 front = customSide ? side : facing;
    RibbonAxes axes;
    axes.right = Add(Scale(right, cos(twist)), Scale(front, sin(twist)));
    axes.facing = Subtract(Scale(front, cos(twist)), Scale(right, sin(twist)));
    axes.up = Cross(direction, axes.right);
    axes.condition = RibbonLength(facing) * RibbonLength(direction) / length;
    return axes;
}

Double3 ExpectedPosition(uint32 c) noexcept {
    const double a = static_cast<double>(ProbeUnit(c, 19, 0));
    const double scale = static_cast<double>(ProbeSigned(c, 20, 2, 0));
    // Hermite 기저 함수다.
    const double start = (1.0 + 2.0 * a) * (1.0 - a) * (1.0 - a);
    const double startTangent = scale * a * (1.0 - a) * (1.0 - a);
    const double end = a * a * (3.0 - 2.0 * a);
    const double endTangent = scale * a * a * (a - 1.0);
    return Add(Add(Scale(ProbeVector(c, 7, 0), start), Scale(ProbeVector(c, 10, 0), startTangent)),
               Add(Scale(ProbeVector(c, 13, 0), end), Scale(ProbeVector(c, 16, 0), endTangent)));
}

struct RibbonNormal {
    Double3 normal;
    Double3 bitangent;
    double condition = 1.0;
    // 카메라 쪽 판정이 0에 가까워 부호가 반올림에 달렸다.
    bool ambiguous = false;
};

RibbonNormal ExpectedNormal(uint32 c) noexcept {
    const uint32 bits = ProbeBits(c, 23, 0);
    const Double3 front = (bits & 1u) != 0 ? ProbeVector(c, 10, 0) : ProbeVector(c, 3, 0);
    const Double3 alongFront = Scale(front, static_cast<double>(ProbeSigned(c, 22, 0, 0)));
    const Double3 alongRight =
        Scale(ProbeVector(c, 7, 0), static_cast<double>(ProbeSigned(c, 21, 0, 0)));
    const Double3 sum = Add(alongFront, alongRight);
    const double length = RibbonLength(sum);
    RibbonNormal result;
    result.normal = Scale(sum, 1.0 / length);
    result.condition = (RibbonLength(alongFront) + RibbonLength(alongRight)) / length;
    const double toCamera = Dot(ProbeVector(c, 24, 0), result.normal);
    if ((bits & 2u) != 0) {
        result.ambiguous = fabs(toCamera) < 1.0e-5 * result.condition;
        result.normal = toCamera < 0.0 ? Scale(result.normal, -1.0) : result.normal;
    }

    result.bitangent = Cross(result.normal, ProbeVector(c, 0, 0));
    return result;
}

// 정점 번호의 단면 쪽·구간 끝·사각형 번호다. 앞쪽 사각형은 번호 그대로이고, 뒤쪽은 대각선이 다른
// 삼각형 둘(UE AppendToIndexBufferCPU의 둘째 반복)이 나오는 순서다.
uint32 ExpectedCorner(uint32 c) noexcept {
    const uint32 bits = ProbeBits(c, 23, 0);
    const uint32 vertexId = (bits >> 8) & 2047u;
    const uint32 flipPair = (bits >> 20) & 511u;
    constexpr uint32 Flipped[] = {1, 3, 0, 2};
    const uint32 pair = vertexId / 4u;
    const uint32 corner = pair < flipPair ? vertexId % 4u : Flipped[vertexId % 4u];
    return corner | (pair << 2);
}

double ExpectedU(uint32 c) noexcept {
    const uint32 mode = (c / 3u) % 4u;
    const uint32 stream = mode == ParticleRibbonUniformDistribution          ? 30u
                          : mode == ParticleRibbonTiledFromStartDistribution ? 32u
                                                                             : 31u;
    return static_cast<double>(ProbeSigned(c, stream, 2, 0)) *
           static_cast<double>(ProbeSigned(c, 33, 1, 0));
}

// 값 묶음 하나의 가장 나쁜 오차다.
struct RibbonErrors {
    double worst = 0.0;
    uint32 failures = 0;
    uint32 worstCase = 0;

    void Add(uint32 c, uint32 word, double expected, double limit) noexcept {
        const double error = fabs(static_cast<double>(BitsToFloat(word)) - expected);
        // NaN도 실패로 센다.
        if (!(error <= limit)) {
            ++failures;
        }

        if (!(error <= worst)) {
            worst = error;
            worstCase = c;
        }
    }

    void Add3(uint32 c, const uint32* words, const Double3& expected, double limit) noexcept {
        Add(c, words[0], expected.x, limit);
        Add(c, words[1], expected.y, limit);
        Add(c, words[2], expected.z, limit);
    }

    void Report(ProbeContext& context, const char* label) const noexcept {
        char detail[160];
        snprintf(detail, sizeof(detail),
                 "%u cases, %u values over the limit, worst error %.3g (case %u)", RibbonCases,
                 failures, worst, worstCase);
        ReportProbe(context, label, failures == 0, detail);
    }
};

void CheckRibbonRecords(ProbeContext& context, const Array<uint32>& words) noexcept {
    // 외적·정규화의 상대 오차와, 비틀림의 sin·cos 절대 오차(8.3절)다. 축의 길이는 √3 안이다.
    constexpr double AxisRelative = 24.0 * FloatUlp;
    constexpr double ValueLimit = 1.0e-5;
    RibbonErrors axisErrors;
    RibbonErrors positionErrors;
    RibbonErrors normalErrors;
    RibbonErrors uvErrors;
    uint32 cornerErrors = 0;
    for (uint32 c = 0; c < RibbonCases; ++c) {
        const uint32* const record = words.Data() + static_cast<usize>(c) * RibbonWordsPerCase;
        const RibbonAxes axes = ExpectedAxes(c);
        const double axisLimit =
            6.0 * (2.0 * SpecTrigAbsolute + AxisRelative * axes.condition) + 1.0e-6;
        axisErrors.Add3(c, record, axes.right, axisLimit);
        axisErrors.Add3(c, record + 4, axes.up, axisLimit);
        axisErrors.Add3(c, record + 8, axes.facing, axisLimit);
        positionErrors.Add3(c, record + 12, ExpectedPosition(c), ValueLimit);
        const RibbonNormal normal = ExpectedNormal(c);
        if (!normal.ambiguous) {
            const double normalLimit = 2.0 * AxisRelative * normal.condition + 1.0e-6;
            normalErrors.Add3(c, record + 16, normal.normal, normalLimit);
            normalErrors.Add3(c, record + 20, normal.bitangent, normalLimit * 2.0);
        }

        const Double3 offset =
            Scale(Add(Scale(ProbeVector(c, 7, 0), static_cast<double>(ProbeSigned(c, 27, 0, 0))),
                      Scale(ProbeVector(c, 10, 0), static_cast<double>(ProbeSigned(c, 28, 0, 0)))),
                  static_cast<double>(ProbeUnit(c, 29, 0)));
        positionErrors.Add3(c, record + 24, offset, ValueLimit);
        uvErrors.Add(c, record[7], ExpectedU(c), ValueLimit);
        cornerErrors += record[3] == ExpectedCorner(c) ? 0u : 1u;
    }

    axisErrors.Report(context, "ParticleRibbon.Axes");
    positionErrors.Report(context, "ParticleRibbon.Position");
    normalErrors.Report(context, "ParticleRibbon.Normal");
    uvErrors.Report(context, "ParticleRibbon.Uv");
    char detail[96];
    snprintf(detail, sizeof(detail), "%u cases, %u wrong vertex numbers", RibbonCases,
             cornerErrors);
    ReportProbe(context, "ParticleRibbon.Numbers", cornerErrors == 0, detail);
}

} // namespace

void RunParticleRibbonProbes(ProbeContext& context, Device& device) noexcept {
    auto pipeline = ComputePipeline(device, shaders::ParticleRibbonProbe, 0, "ProbeRecords");
    if (!pipeline) {
        ReportProbe(context, "ParticleRibbon.Axes", false, "pipeline creation failed");
        PrintDeviceError(device);
        return;
    }

    constexpr uint32 RecordBytes = RibbonWordsPerRecord * sizeof(uint32);
    StorageBuffer records;
    Array<uint32> words(context.allocator);
    bool ok =
        CreateStorage(device, context.allocator, RibbonCases * RibbonRecordsPerCase * RecordBytes,
                      RecordBytes, false, records);
    auto frame = ok ? device.BeginPass(PassDesc{})
                    : Result<CommandContext*>::Failure(ErrorCode::OutOfMemory);
    if (frame) {
        ProbeConstants constants;
        constants.control.y = RibbonCases;
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline.Value());
        commands.SetWritableBufferView(0, records.view);
        ok = commands.SetDrawConstants(ConstantBytes(constants)).IsOk();
        commands.Dispatch(RibbonCases / RibbonGroupThreads);
        ok = device.EndFrame().IsOk() && ok &&
             ReadWords(device, records.buffer, words,
                       static_cast<usize>(RibbonCases) * RibbonWordsPerCase);
    } else {
        ok = false;
    }

    Release(device, records);
    device.Retire(pipeline.Value());
    if (!ok) {
        ReportProbe(context, "ParticleRibbon.Axes", false, "dispatch or readback failed");
        PrintDeviceError(device);
        return;
    }

    CheckRibbonRecords(context, words);
}

} // namespace sandbox::engine_shaders
