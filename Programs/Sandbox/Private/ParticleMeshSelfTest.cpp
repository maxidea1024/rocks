#include "EngineShaderComputeProbes.h"
#include "SandboxShaders.h"

#include <Shared/ParticleMeshRecordLayout.h>

// mesh 입자의 변환 식 probe의 CPU 쪽이다(Docs/Design/Renderer 53.13c절 6 FU13c). 기준은 UE
// NiagaraMeshParticleUtils.ush의 정의를 double로 따로 쓴 것이다: 셰이더는 시뮬레이션 공간에서
// 행렬로 계산하고, 여기서는 메시 축 벡터를 하나씩 월드 공간에서 돌린다.
namespace sandbox::engine_shaders {

namespace {

using namespace rocks;
using namespace rocks::graphics;
using namespace rocks::render;

constexpr uint32 MeshCases = 4096;
constexpr uint32 MeshGroupThreads = 64;
constexpr uint32 MeshRecordsPerCase = 7;
constexpr uint32 MeshWordsPerRecord = 4;
constexpr uint32 MeshWordsPerCase = MeshRecordsPerCase * MeshWordsPerRecord;
// 두 방향이 나란하다고 보는 경계(UE 0.99) 둘레의 이 폭 안은 단정도 판정이 갈릴 수 있다.
constexpr double MeshParallelThreshold = 0.99;
constexpr double MeshAmbiguousWidth = 1.0e-5;

struct Rotation {
    Double3 axis;
    double w = 1.0;
};

Rotation MeshRotation(uint32 c, uint32 stream) noexcept {
    const Double3 axis = ProbeVector(c, stream, 0);
    const double w = static_cast<double>(ProbeSigned(c, stream + 3u, 0, 0));
    const double inverse = 1.0 / sqrt(Dot(axis, axis) + w * w);
    return Rotation{Scale(axis, inverse), w * inverse};
}

Double3 Rotate(const Rotation& rotation, const Double3& value) noexcept {
    const Double3 twice = Scale(Cross(rotation.axis, value), 2.0);
    return Add(Add(value, Scale(twice, rotation.w)), Cross(rotation.axis, twice));
}

Double3 Multiply(const Double3& left, const Double3& right) noexcept {
    return Double3{left.x * right.x, left.y * right.y, left.z * right.z};
}

// 시뮬레이션 공간의 축들(월드 방향)이다. local이 아니면 월드 축이다.
struct SimulationAxes {
    Double3 x{1.0, 0.0, 0.0};
    Double3 y{0.0, 1.0, 0.0};
    Double3 z{0.0, 0.0, 1.0};

    Double3 ToWorld(const Double3& value) const noexcept {
        return Add(Add(Scale(x, value.x), Scale(y, value.y)), Scale(z, value.z));
    }

    Double3 FromWorld(const Double3& value) const noexcept {
        return Double3{Dot(value, x), Dot(value, y), Dot(value, z)};
    }
};

struct MeshExpectation {
    Double3 scaled[3];
    Double3 translation;
    Double3 directions[3];
    // facing 기저의 대체 축 판정이 경계에 걸렸다.
    bool ambiguous = false;
};

bool NearlyParallel(double cosine, bool& ambiguous) noexcept {
    ambiguous = ambiguous || fabs(fabs(cosine) - MeshParallelThreshold) < MeshAmbiguousWidth;
    return fabs(cosine) > MeshParallelThreshold;
}

// facing 기저의 월드 축들이다.
SimulationAxes ExpectedFacing(uint32 c, const SimulationAxes& simulation,
                              const SimulationAxes& object, bool& ambiguous) noexcept {
    const Rotation view = MeshRotation(c, 31);
    const uint32 mode = c & 3u;
    Double3 facing = Scale(Rotate(view, Double3{0.0, 0.0, 1.0}), -1.0);
    if (mode == ParticleMeshFacingVelocity) {
        facing = simulation.ToWorld(Normalize(ProbeVector(c, 20, 0)));
    } else if (mode == ParticleMeshFacingCameraPosition) {
        facing = Normalize(ProbeVector(c, 35, 0));
    }

    SimulationAxes result;
    if ((c & 4u) != 0) {
        const Double3 stored = Normalize(ProbeVector(c, 4, 0));
        const Double3 axis = (c & 8u) != 0 ? stored : object.ToWorld(stored);
        // 대체 축은 시뮬레이션 공간의 X나 Z다.
        const Double3 replacement =
            NearlyParallel(Dot(axis, simulation.z), ambiguous) ? simulation.x : simulation.z;
        const Double3 reference =
            NearlyParallel(Dot(facing, axis), ambiguous) ? replacement : facing;
        result.z = axis;
        result.y = Normalize(Cross(axis, reference));
        result.x = Cross(result.y, axis);
        return result;
    }

    Double3 reference = Rotate(view, Double3{0.0, 1.0, 0.0});
    if (mode != ParticleMeshFacingCameraPlane) {
        reference = NearlyParallel(facing.z, ambiguous)
                        ? Double3{facing.z > 0.0 ? -1.0 : 1.0, 0.0, 0.0}
                        : Double3{0.0, 0.0, 1.0};
    }

    result.x = facing;
    result.y = Normalize(Cross(reference, facing));
    result.z = Cross(facing, result.y);
    return result;
}

MeshExpectation ExpectedTransform(uint32 c) noexcept {
    MeshExpectation result;
    const Rotation objectRotation = MeshRotation(c, 0);
    SimulationAxes object;
    object.x = Rotate(objectRotation, object.x);
    object.y = Rotate(objectRotation, object.y);
    object.z = Rotate(objectRotation, object.z);
    const SimulationAxes simulation = (c & 32u) != 0 ? object : SimulationAxes{};
    const bool faces = (c & 3u) != ParticleMeshFacingDefault;
    const SimulationAxes facing =
        faces ? ExpectedFacing(c, simulation, object, result.ambiguous) : SimulationAxes{};

    // 메시 회전, 입자 회전, facing 순서로 돌린다.
    const Rotation meshRotation = MeshRotation(c, 10);
    const Rotation particleRotation = MeshRotation(c, 23);
    const auto turn = [&](const Double3& value) noexcept {
        const Double3 turned = Rotate(particleRotation, Rotate(meshRotation, value));
        return faces ? simulation.FromWorld(facing.ToWorld(turned)) : turned;
    };

    const Double3 particleScale = ProbeVector(c, 27, 0);
    const Double3 scale = Multiply(particleScale, ProbeVector(c, 7, 0));
    const double scales[3] = {scale.x, scale.y, scale.z};
    const Double3 units[3] = {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const Double3 direction = turn(units[axis]);
        result.scaled[axis] = Scale(direction, scales[axis]);
        result.directions[axis] = Scale(direction, scales[axis] < 0.0 ? -1.0 : 1.0);
    }

    const Double3 meshOffset = ProbeVector(c, 14, 0);
    const Double3 offset = (c & 16u) != 0 ? simulation.FromWorld(meshOffset)
                                          : turn(Multiply(meshOffset, particleScale));
    const Double3 toCamera =
        Scale(Normalize(ProbeVector(c, 35, 0)), static_cast<double>(ProbeSigned(c, 30, 0, 0)));
    result.translation = Add(Add(ProbeVector(c, 17, 0), simulation.FromWorld(toCamera)), offset);
    return result;
}

// 값 묶음 하나의 가장 나쁜 오차다.
struct MeshErrors {
    double worst = 0.0;
    uint32 failures = 0;
    uint32 worstCase = 0;

    void Add3(uint32 c, const uint32* words, const Double3& expected, double limit) noexcept {
        const double values[3] = {expected.x, expected.y, expected.z};
        for (uint32 index = 0; index < 3; ++index) {
            const double error =
                fabs(static_cast<double>(BitsToFloat(words[index])) - values[index]);
            // NaN도 실패로 센다.
            if (!(error <= limit)) {
                ++failures;
            }

            if (!(error <= worst)) {
                worst = error;
                worstCase = c;
            }
        }
    }

    void Report(ProbeContext& context, const char* label) const noexcept {
        char detail[160];
        snprintf(detail, sizeof(detail),
                 "%u cases, %u values over the limit, worst error %.3g (case %u)", MeshCases,
                 failures, worst, worstCase);
        ReportProbe(context, label, failures == 0, detail);
    }
};

void CheckMeshRecords(ProbeContext& context, const Array<uint32>& words) noexcept {
    // 연산 60번 안쪽이고, 0.99 판정이 외적의 조건수를 1 / √(1 − 0.99²) ≈ 7로 막는다. 값의 크기는 5
    // 안이다.
    constexpr double Limit = 60.0 * 7.1 * FloatUlp;
    MeshErrors scaledErrors;
    MeshErrors translationErrors;
    MeshErrors directionErrors;
    uint32 ambiguous = 0;
    for (uint32 c = 0; c < MeshCases; ++c) {
        const uint32* const record = words.Data() + static_cast<usize>(c) * MeshWordsPerCase;
        const MeshExpectation expected = ExpectedTransform(c);
        if (expected.ambiguous) {
            ++ambiguous;
            continue;
        }

        for (uint32 axis = 0; axis < 3; ++axis) {
            scaledErrors.Add3(c, record + axis * MeshWordsPerRecord, expected.scaled[axis], Limit);
            directionErrors.Add3(c, record + (4u + axis) * MeshWordsPerRecord,
                                 expected.directions[axis], Limit);
        }

        translationErrors.Add3(c, record + 3u * MeshWordsPerRecord, expected.translation, Limit);
    }

    scaledErrors.Report(context, "ParticleMesh.Axes");
    translationErrors.Report(context, "ParticleMesh.Translation");
    directionErrors.Report(context, "ParticleMesh.Directions");
    char detail[96];
    snprintf(detail, sizeof(detail), "%u of %u cases sit on the parallel limit", ambiguous,
             MeshCases);
    // 건너뛴 사례가 많으면 시험이 비어 있는 것이다.
    ReportProbe(context, "ParticleMesh.Coverage", ambiguous < 8u, detail);
}

} // namespace

void RunParticleMeshProbes(ProbeContext& context, Device& device) noexcept {
    auto pipeline = ComputePipeline(device, shaders::ParticleMeshProbe, 0, "ProbeRecords");
    if (!pipeline) {
        ReportProbe(context, "ParticleMesh.Axes", false, "pipeline creation failed");
        PrintDeviceError(device);
        return;
    }

    constexpr uint32 RecordBytes = MeshWordsPerRecord * sizeof(uint32);
    StorageBuffer records;
    Array<uint32> words(context.allocator);
    bool ok = CreateStorage(device, context.allocator, MeshCases * MeshRecordsPerCase * RecordBytes,
                            RecordBytes, false, records);
    auto frame = ok ? device.BeginPass(PassDesc{})
                    : Result<CommandContext*>::Failure(ErrorCode::OutOfMemory);
    if (frame) {
        ProbeConstants constants;
        constants.control.y = MeshCases;
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline.Value());
        commands.SetWritableBufferView(0, records.view);
        ok = commands.SetDrawConstants(ConstantBytes(constants)).IsOk();
        commands.Dispatch(MeshCases / MeshGroupThreads);
        ok = device.EndFrame().IsOk() && ok &&
             ReadWords(device, records.buffer, words,
                       static_cast<usize>(MeshCases) * MeshWordsPerCase);
    } else {
        ok = false;
    }

    Release(device, records);
    device.Retire(pipeline.Value());
    if (!ok) {
        ReportProbe(context, "ParticleMesh.Axes", false, "dispatch or readback failed");
        PrintDeviceError(device);
        return;
    }

    CheckMeshRecords(context, words);
}

} // namespace sandbox::engine_shaders
