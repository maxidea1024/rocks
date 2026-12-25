#include "EngineShaderComputeProbes.h"
#include "SandboxShaders.h"

// temporal super resolution 순수 함수 probe의 CPU 쪽이다(Docs/Design/Renderer 54.2절 11항 TS2·
// 54.4절 TS4a·54.5절 TS4b).
// 기준은 정의를 double로 따로 쓴 것이다: 부호화는 되돌린 값이 눈금 절반 안인가를, 색 공간은 왕복과
// 정의를 본다.
namespace sandbox::engine_shaders {

namespace {

using namespace rocks;
using namespace rocks::graphics;

constexpr uint32 SuperCases = 4096;
constexpr uint32 SuperGroupThreads = 64;
constexpr uint32 SuperRecordsPerCase = 17;
constexpr uint32 SuperWordsPerRecord = 4;
constexpr uint32 SuperWordsPerCase = SuperRecordsPerCase * SuperWordsPerRecord;
constexpr uint32 SuperZeroCases = 4;
constexpr uint32 SuperLongCases = 8;
constexpr double SuperPi = 3.14159265358979323846;
// 셰이더 부호화의 눈금이다(SuperResolutionEncoding.rsh).
constexpr double VectorSteps = 32767.0;
constexpr double HoleLengthSteps = 32.0;
constexpr double HoleAngles = 32.0;
constexpr double HoleLongest = 8190.5 / 32.0;
constexpr double OrthoSteps = 8388607.0;
constexpr double OffsetSteps = 254.0;
constexpr double JacobianSteps = 127.0;
constexpr double BoundarySteps = 1023.0;
constexpr double LongestEdge = 7.0;
constexpr double ThinSteps = 127.0;
constexpr double CoverageSteps = 63.0;
constexpr uint32 HoleMask = (1u << 18) - 1u;

double Record(const uint32* record, uint32 index, uint32 component) noexcept {
    return static_cast<double>(BitsToFloat(record[index * SuperWordsPerRecord + component]));
}

// 값 묶음 하나의 가장 나쁜 오차(한도에 대한 비)다.
struct SuperErrors {
    double worst = 0.0;
    uint32 failures = 0;
    uint32 worstCase = 0;

    void Check(uint32 c, double value, double expected, double limit) noexcept {
        const double ratio = fabs(value - expected) / limit;
        // NaN도 실패로 센다.
        if (!(ratio <= 1.0)) {
            ++failures;
        }

        if (!(ratio <= worst)) {
            worst = ratio;
            worstCase = c;
        }
    }

    void Require(uint32 c, bool passed) noexcept {
        Check(c, passed ? 0.0 : 2.0, 0.0, 1.0);
    }

    void Report(ProbeContext& context, const char* label) const noexcept {
        char detail[160];
        snprintf(detail, sizeof(detail),
                 "%u cases, %u values over the limit, worst %.3g of the limit (case %u)",
                 SuperCases, failures, worst, worstCase);
        ReportProbe(context, label, failures == 0, detail);
    }
};

void CheckEncoding(uint32 c, const uint32* record, SuperErrors& errors) noexcept {
    const double scale = c < SuperZeroCases ? 0.0 : 1.0;
    for (uint32 axis = 0; axis < 2; ++axis) {
        const double motion = static_cast<double>(ProbeSigned(c, axis, 1, 0)) * scale;
        // m = 2r²이므로 r의 눈금 절반이 4r·dr이 된다.
        const double step = 0.51 / VectorSteps;
        const double limit =
            4.0 * sqrt(fabs(motion) * 0.5) * step + 2.0 * step * step + 8.0 * FloatUlp;
        const double decoded = Record(record, 0, 1 + axis);
        errors.Check(c, decoded, motion, limit);
        const double offset = static_cast<double>(ProbeSigned(c, 5 + axis, -1, 0)) * scale;
        const double decodedOffset = Record(record, 3, 2 + axis);
        errors.Check(c, decodedOffset, offset, 0.51 / OffsetSteps);
        if (c < SuperZeroCases) {
            // 멈춘 화면이 저절로 흐르지 않도록 0은 정확해야 한다.
            errors.Require(c, decoded == 0.0 && decodedOffset == 0.0);
        }
    }

    const uint32 holeBits = record[3];
    errors.Require(c, (holeBits & ~HoleMask) == 0u);
    const double angle = Record(record, 1, 0);
    const double length = Record(record, 1, 1);
    if (c >= SuperZeroCases && c < SuperLongCases) {
        errors.Require(c, length >= HoleLongest);
    } else {
        const int exponent = static_cast<int>(c % 12u) - 5;
        const double x = static_cast<double>(ProbeSigned(c, 2, exponent, 0)) * scale;
        const double y = static_cast<double>(ProbeSigned(c, 3, exponent, 0)) * scale;
        const double expected = sqrt(x * x + y * y);
        // 길이는 올림이라 줄어들지 않는다.
        errors.Check(c, length, expected + 0.5 / HoleLengthSteps, 0.51 / HoleLengthSteps);
        if (expected > 0.0) {
            const double difference = fabs(angle - atan2(y, x));
            errors.Check(c, fmin(difference, 2.0 * SuperPi - difference), 0.0,
                         1.02 * SuperPi / HoleAngles);
        }
    }

    const double deviceZ = static_cast<double>(ProbeUnit(c, 4, 0));
    const uint32 occluder = record[SuperWordsPerRecord + 2];
    errors.Require(c, (occluder & HoleMask) == holeBits);
    errors.Check(c, Record(record, 1, 3), deviceZ, fmax(deviceZ * 0.000977, 6.2e-8));
    const uint32 high = record[2 * SuperWordsPerRecord];
    const uint32 low = record[2 * SuperWordsPerRecord + 1];
    errors.Require(c, (high >> 9) == (low >> 9));
    errors.Require(c, record[2 * SuperWordsPerRecord + 3] == holeBits);
    errors.Check(c, Record(record, 2, 2), deviceZ, 1.5 / OrthoSteps);
}

void CheckColorSpaces(uint32 c, const uint32* record, SuperErrors& errors) noexcept {
    const double exposure = ldexp(1.0, static_cast<int>(c % 16u) - 6);
    double color[3] = {};
    for (uint32 channel = 0; channel < 3; ++channel) {
        color[channel] = static_cast<double>(ProbeUnit(c, 7 + channel, 0)) * exposure;
        const double value = color[channel];
        // 1 − x로 되돌리므로 상대 오차가 (값 ÷ 더하는 값 + 1)배 커진다.
        const double guideLimit = 8.0 * FloatUlp * value * (value / 0.17 + 1.0) + 1.0e-7;
        const double blendLimit = 8.0 * FloatUlp * value * (value + 1.0) + 1.0e-7;
        errors.Check(c, Record(record, 4, channel), value, guideLimit);
        errors.Check(c, Record(record, 5, channel), value, blendLimit);
        const double guide = value / (value + 0.17);
        errors.Check(c, Record(record, 6, channel), guide * guide, 8.0 * FloatUlp);
    }

    const double luma4 = color[0] + 2.0 * color[1] + color[2];
    errors.Check(c, Record(record, 4, 3), luma4, 8.0 * FloatUlp * (luma4 + 1.0));
    errors.Check(c, Record(record, 5, 3), fmax(1.0 / (luma4 + 4.0), 0.0001), 8.0 * FloatUlp);
    const double luma = 0.299 * color[0] + 0.587 * color[1] + 0.114 * color[2];
    errors.Check(c, Record(record, 6, 3), luma / (luma + 0.5), 8.0 * FloatUlp);
}

double Saturate(double value) noexcept {
    return fmin(fmax(value, 0.0), 1.0);
}

double Mitchell(double x) noexcept {
    // Mitchell–Netravali 정의(B = C = 1/3)다.
    constexpr double B = 1.0 / 3.0;
    constexpr double C = 1.0 / 3.0;
    const double d = fabs(x);
    if (d < 1.0) {
        return ((12.0 - 9.0 * B - 6.0 * C) * d * d * d + (-18.0 + 12.0 * B + 6.0 * C) * d * d +
                6.0 - 2.0 * B) /
               6.0;
    }

    if (d < 2.0) {
        return ((-B - 6.0 * C) * d * d * d + (6.0 * B + 30.0 * C) * d * d +
                (-12.0 * B - 48.0 * C) * d + 8.0 * B + 24.0 * C) /
               6.0;
    }

    return 0.0;
}

void CheckKernels(uint32 c, const uint32* record, SuperErrors& errors) noexcept {
    const double scale = static_cast<double>(ProbeUnit(c, 10, 0)) * 4.0;
    const Double3 delta = ProbeVector(c, 11, 0);
    const double squared = Saturate(scale * scale * (delta.x * delta.x + delta.y * delta.y));
    const double weight = Saturate(0.9 * squared * squared - 1.9 * squared + 1.0 + 0.005);
    errors.Check(c, Record(record, 7, 0), weight, 40.0 * FloatUlp);
    const double blend = fmax(static_cast<double>(ProbeUnit(c, 13, 0)), 1.0e-4);
    const double previous = (1.0 - blend) / blend;
    errors.Check(c, Record(record, 7, 1), previous, 8.0 * FloatUlp * (previous + 1.0));
    const double at = static_cast<double>(ProbeSigned(c, 14, 1, 0)) * 1.25;
    errors.Check(c, Record(record, 7, 2), Mitchell(at), 64.0 * FloatUlp);
    const double alpha = static_cast<double>(ProbeUnit(c, 15, 0));
    // 문턱은 단정도 상수다.
    const double snapped = alpha > static_cast<double>(0.995f)
                               ? 1.0
                               : (alpha < static_cast<double>(0.005f) ? 0.0 : alpha);
    errors.Check(c, Record(record, 7, 3), snapped, FloatUlp);
    const Double3 values[3] = {ProbeVector(c, 16, 0), ProbeVector(c, 19, 0), ProbeVector(c, 22, 0)};
    const double axes[3][3] = {{values[0].x, values[1].x, values[2].x},
                               {values[0].y, values[1].y, values[2].y},
                               {values[0].z, values[1].z, values[2].z}};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double a = axes[axis][0];
        const double b = axes[axis][1];
        const double d = axes[axis][2];
        const double middle = a + b + d - fmin(a, fmin(b, d)) - fmax(a, fmax(b, d));
        errors.Check(c, Record(record, 8, axis), middle, FloatUlp);
    }
}

// 가장자리 탐색 한쪽이다. kind 0은 끝까지 갔다, 1은 가장자리 쪽, 2는 제 쪽에서 멈췄다.
struct EdgeSearch {
    double steps = 0.0;
    uint32 kind = 0;
};

// 가장자리 쪽 몫의 허용 범위다. 한쪽만 멈추면 그쪽 끝에서 윤곽선이 화소 모서리를 지나고, 양쪽이
// 같은 쪽으로 멈추면 가까운 끝을 가장 긴 가장자리의 기울기로 잇는다.
struct EdgeShare {
    double limit = 0.0;
    double slope = 0.0;
    bool found = false;
};

EdgeShare FindEdgeShare(const EdgeSearch& forward, const EdgeSearch& backward,
                        uint32 kind) noexcept {
    constexpr double Shortest = 1.0 / (LongestEdge + 1.0);
    const double slope = fmax(1.0 / (1.0 + forward.steps + backward.steps), Shortest);
    EdgeShare share;
    share.found = forward.kind == kind || backward.kind == kind;
    if (forward.kind == kind && backward.kind == kind) {
        share.limit = (fmin(forward.steps, backward.steps) + 0.5) * Shortest;
        share.slope = forward.steps == backward.steps  ? 0.0
                      : forward.steps < backward.steps ? -Shortest
                                                       : Shortest;
    } else if (forward.kind == kind) {
        share.limit = (forward.steps + 0.5) * slope;
        share.slope = -slope;
    } else if (backward.kind == kind) {
        share.limit = (backward.steps + 0.5) * slope;
        share.slope = slope;
    }

    return share;
}

void CheckEdgeBoundary(uint32 c, const uint32* record, SuperErrors& errors) noexcept {
    const EdgeSearch forward{static_cast<double>(c & 7u), (c >> 6) % 3u};
    const EdgeSearch backward{static_cast<double>((c >> 3) & 7u), (c >> 8) % 3u};
    const EdgeShare own = FindEdgeShare(forward, backward, 2);
    const EdgeShare edge = FindEdgeShare(forward, backward, 1);
    const double most = own.found ? own.limit : 1.0;
    // 파고드는 가장자리는 방향이 반대다.
    const double least = fmax(edge.found ? 1.0 - edge.limit : 0.0, 1.0 / BoundarySteps);
    const double x = Record(record, 13, 0);
    const double y = Record(record, 13, 1);
    const double sign = (c >> 11) != 0u ? 1.0 : -1.0;
    const bool alongX = ((c >> 10) & 1u) == 0u;
    const double toward = (alongX ? x : y) * sign;
    const double across = alongX ? y : x;
    errors.Require(c, toward > 0.0);
    // 정확히 절반이면 단정도 반올림이 기울기를 쓸지 가른다.
    if (fabs(most - 0.5) < 1.0e-6 || fabs(least - 0.5) < 1.0e-6) {
        return;
    }

    const double share = fmax(least, fmin(most, 0.5));
    const double inclination = least > 0.5 ? -edge.slope : (most < 0.5 ? own.slope : 0.0);
    // 벡터는 윤곽선에 수직이고, 끝은 벡터 쪽 화소 모서리다. 윤곽선은 이웃 쪽 변에서 share만큼
    // 들어온 점을 지난다.
    const double length = sqrt(1.0 + inclination * inclination);
    const double expected = (share + 0.5 * fabs(inclination)) / length;
    errors.Check(c, toward, expected / length, 16.0 * FloatUlp);
    errors.Check(c, across, expected * inclination / length, 16.0 * FloatUlp);
}

void CheckField(uint32 c, const uint32* record, SuperErrors& errors) noexcept {
    const double scale = c < SuperZeroCases ? 0.0 : 1.0;
    double decoded[4] = {};
    for (uint32 index = 0; index < 4; ++index) {
        const double value = static_cast<double>(ProbeSigned(c, 25 + index, 1, 0)) * scale;
        decoded[index] = Record(record, 9, index);
        const double step = 0.51 / JacobianSteps;
        errors.Check(c, decoded[index], value,
                     4.0 * sqrt(fabs(value) * 0.5) * step + 2.0 * step * step + 8.0 * FloatUlp);
        errors.Require(c, c >= SuperZeroCases || decoded[index] == 0.0);
    }

    const double deltaX = static_cast<double>(ProbeSigned(c, 31, -1, 0));
    const double deltaY = static_cast<double>(ProbeSigned(c, 32, -1, 0));
    for (uint32 axis = 0; axis < 2; ++axis) {
        errors.Check(c, Record(record, 10, axis),
                     deltaX * decoded[axis] + deltaY * decoded[2 + axis], 16.0 * FloatUlp);
    }

    // 이전 화면에서 이력 화소의 두 변이다. 줄어든 변은 1로 센다.
    const double sideX = fmax(hypot(1.0 - decoded[0], decoded[1]), 1.0);
    const double sideY = fmax(hypot(decoded[2], 1.0 - decoded[3]), 1.0);
    errors.Check(c, Record(record, 10, 2), 1.0 / (sideX * sideY), 16.0 * FloatUlp);

    const double boundary[2] = {static_cast<double>(ProbeSigned(c, 29, 0, 0)) * scale,
                                static_cast<double>(ProbeSigned(c, 30, 0, 0)) * scale};
    const int32 neighbor[2] = {static_cast<int32>(c % 3u) - 1,
                               static_cast<int32>((c / 3u) % 3u) - 1};
    for (uint32 axis = 0; axis < 2; ++axis) {
        errors.Require(c, static_cast<int32>(record[11 * SuperWordsPerRecord + axis]) ==
                              neighbor[axis]);
        errors.Check(c, Record(record, 11, 2 + axis), boundary[axis], 0.51 / BoundarySteps);
    }

    // 이력 화소에서 이웃 쪽으로 가장 먼 모서리가 윤곽선을 넘는가다. 선에 닿은 사례는 가르지 않는다.
    const double size = 0.25 + 0.75 * static_cast<double>(ProbeUnit(c, 33, 0));
    const double center[2] = {deltaX, deltaY};
    double beyond = 0.0;
    for (uint32 axis = 0; axis < 2; ++axis) {
        const double corner = boundary[axis] < 0.0 ? -0.5 : 0.5;
        const double line = corner - boundary[axis];
        beyond += (center[axis] + corner * size - line) * boundary[axis];
    }

    if (c < SuperZeroCases || fabs(beyond) > 1.0e-5) {
        errors.Require(c, record[12 * SuperWordsPerRecord] == (beyond > 0.0 ? 1u : 0u));
    }

    CheckEdgeBoundary(c, record, errors);
}

// 버림으로 부호화한 눈금이 값과 한 눈금 안인가다. 단정도 곱이 정수를 넘나드는 만큼은 봐준다.
bool FloorsTo(uint32 steps, double value) noexcept {
    const double found = static_cast<double>(steps);
    return found <= value + 1.0e-4 && found >= value - 1.0 - 1.0e-4;
}

void CheckThinGeometry(uint32 c, const uint32* record, SuperErrors& errors) noexcept {
    const uint32* const encoded = record + static_cast<usize>(14) * SuperWordsPerRecord;
    const uint32 thinSteps = encoded[0] >> 1;
    errors.Require(c, (encoded[0] & 1u) == (c & 1u));
    errors.Require(c, FloorsTo(thinSteps, static_cast<double>(ProbeUnit(c, 34, 0)) * ThinSteps));
    // 한 눈금은 0이다.
    const double weight = thinSteps > 1 ? static_cast<double>(thinSteps) / ThinSteps : 0.0;
    errors.Check(c, Record(record, 14, 1), weight, 2.0 * FloatUlp);

    const uint32 coverageSteps = encoded[2] >> 2;
    const double coverage = static_cast<double>(ProbeUnit(c, 35, 0)) * CoverageSteps +
                            static_cast<double>(ProbeUnit(c, 36, 0));
    errors.Require(c, coverageSteps <= 63u && FloorsTo(coverageSteps, coverage));
    errors.Require(c, (encoded[2] & 1u) == ((c >> 1) & 1u));
    errors.Require(c, ((encoded[2] >> 1) & 1u) == ((c >> 2) & 1u));
    errors.Check(c, Record(record, 14, 3), static_cast<double>(coverageSteps) / CoverageSteps,
                 2.0 * FloatUlp);
    errors.Require(c, Record(record, 15, 0) == static_cast<double>((c >> 1) & 1u));
    errors.Require(c, Record(record, 15, 1) == static_cast<double>((c >> 2) & 1u));

    // 지수 이동 평균의 분산(λ ÷ (2 − λ))과 이웃 아홉의 합으로 쓴 t 값이다.
    const double missing =
        fmax(9.0 * static_cast<double>(ProbeUnit(c, 37, 0)) - static_cast<double>(c % 10u), 0.0);
    const double variance = 2.25 * static_cast<double>(ProbeUnit(c, 38, 0));
    const double distance = missing / sqrt((variance + 1.0e-6) * 72.0 * 0.1 / 1.9);
    errors.Check(c, Record(record, 15, 2), distance, 1.0e-5 * (distance + 1.0));
    const double away = fabs(static_cast<double>(ProbeUnit(c, 39, 0)) - 0.5) + 0.02;
    errors.Check(c, Record(record, 15, 3), away * exp(-20.0 * away) * 10.0 / 0.184, 1.0e-5);

    const float center = ProbeUnit(c, 43, 0);
    const float threshold = 0.25f * ProbeUnit(c, 46, 0);
    double sides = 0.0;
    double nearest = 1.0;
    for (uint32 side = 0; side < 2; ++side) {
        const double over = static_cast<double>(center) -
                            static_cast<double>(ProbeUnit(c, 44 + side, 0)) -
                            static_cast<double>(threshold);
        sides += over > 0.0 ? 1.0 : 0.0;
        nearest = fmin(nearest, fabs(over));
    }

    // 문턱에 닿은 사례는 반올림이 가른다.
    if (nearest > 1.0e-6) {
        errors.Require(c, Record(record, 16, 0) == sides);
    }

    // 가운데가 양쪽 모두 넘고, 두 이웃의 합이 3이면 절반, 4면 전부다.
    const uint32 along = (c / 3u) % 3u + (c / 9u) % 3u;
    const double amount = c % 3u == 2u && along > 2u ? 0.5 * static_cast<double>(along - 2u) : 0.0;
    errors.Require(c, Record(record, 16, 1) == amount);

    const double translucent = static_cast<double>(ProbeUnit(c, 40, 0));
    const double opaque =
        static_cast<double>(ProbeUnit(c, 41, 0)) * static_cast<double>(ProbeUnit(c, 42, 0));
    const double share = translucent / (translucent + opaque + 0.0005);
    errors.Check(c, Record(record, 16, 2), share, 1.0e-6);
    const double left = fmax(0.6 - share, 0.0);
    const bool trims = (c & 1u) != 0u || share > 0.6;
    if (fabs(share - 0.6) > 1.0e-6) {
        errors.Check(c, Record(record, 16, 3), trims ? fmin(left * left * 3.33, 1.0) : 1.0, 1.0e-5);
    }
}

} // namespace

void RunSuperResolutionProbes(ProbeContext& context, Device& device) noexcept {
    auto pipeline = ComputePipeline(device, shaders::SuperResolutionProbe, 0, "ProbeRecords");
    if (!pipeline) {
        ReportProbe(context, "SuperResolution.Encoding", false, "pipeline creation failed");
        PrintDeviceError(device);
        return;
    }

    constexpr uint32 RecordBytes = SuperWordsPerRecord * sizeof(uint32);
    StorageBuffer records;
    Array<uint32> words(context.allocator);
    bool ok =
        CreateStorage(device, context.allocator, SuperCases * SuperRecordsPerCase * RecordBytes,
                      RecordBytes, false, records);
    auto frame = ok ? device.BeginPass(PassDesc{})
                    : Result<CommandContext*>::Failure(ErrorCode::OutOfMemory);
    if (frame) {
        ProbeConstants constants;
        constants.control.y = SuperCases;
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline.Value());
        commands.SetWritableBufferView(0, records.view);
        ok = commands.SetDrawConstants(ConstantBytes(constants)).IsOk();
        commands.Dispatch(SuperCases / SuperGroupThreads);
        ok = device.EndFrame().IsOk() && ok &&
             ReadWords(device, records.buffer, words,
                       static_cast<usize>(SuperCases) * SuperWordsPerCase);
    } else {
        ok = false;
    }

    Release(device, records);
    device.Retire(pipeline.Value());
    if (!ok) {
        ReportProbe(context, "SuperResolution.Encoding", false, "dispatch or readback failed");
        PrintDeviceError(device);
        return;
    }

    SuperErrors encoding;
    SuperErrors colorSpaces;
    SuperErrors kernels;
    SuperErrors field;
    SuperErrors thinGeometry;
    for (uint32 c = 0; c < SuperCases; ++c) {
        const uint32* const record = words.Data() + static_cast<usize>(c) * SuperWordsPerCase;
        CheckEncoding(c, record, encoding);
        CheckColorSpaces(c, record, colorSpaces);
        CheckKernels(c, record, kernels);
        CheckField(c, record, field);
        CheckThinGeometry(c, record, thinGeometry);
    }

    encoding.Report(context, "SuperResolution.Encoding");
    colorSpaces.Report(context, "SuperResolution.ColorSpace");
    kernels.Report(context, "SuperResolution.Kernel");
    field.Report(context, "SuperResolution.Field");
    thinGeometry.Report(context, "SuperResolution.ThinGeometry");
}

} // namespace sandbox::engine_shaders
