#include "EngineShaderComputeProbes.h"
#include "SandboxShaders.h"

#include <Shared/ParticleSpriteRecordLayout.h>

// sprite 입자의 기저·모서리·SubUV 식 probe의 CPU 쪽이다(Docs/Design/Renderer 53.13절 7절 FU13a).
// 기준은 UE NiagaraSpriteVertexFactory.ush의 정의를 double로 따로 쓴 것이다.
namespace sandbox::engine_shaders {

namespace {

using namespace rocks;
using namespace rocks::graphics;
using namespace rocks::render;

constexpr uint32 AlignmentCount = 3;
constexpr uint32 FacingCount = 5;
// 방식 조합마다 256번이다(그룹 64의 배수).
constexpr uint32 SpriteCases = AlignmentCount * FacingCount * 256u;
constexpr uint32 SpriteGroupThreads = 64;
constexpr uint32 RecordsPerCase = 5;
constexpr uint32 WordsPerRecord = 4;
constexpr uint32 WordsPerCase = RecordsPerCase * WordsPerRecord;

struct SpriteBasis {
    Double3 right;
    Double3 up;
    // 정규화한 외적의 상대 오차 배율이다(두 벡터가 나란할수록 크다).
    double condition = 1.0;
};

double Length(const Double3& value) noexcept {
    return sqrt(Dot(value, value));
}

Double3 Negate(const Double3& value) noexcept {
    return Scale(value, -1.0);
}

Double3 Mix(const Double3& a, const Double3& b, double weight) noexcept {
    return Add(Scale(a, 1.0 - weight), Scale(b, weight));
}

// a × b의 방향이다. condition은 |a||b| / |a × b|다.
Double3 CrossDirection(const Double3& a, const Double3& b, double& condition) noexcept {
    const Double3 value = Cross(a, b);
    const double length = Length(value);
    condition = Length(a) * Length(b) / length;
    return Scale(value, 1.0 / length);
}

SpriteBasis ExpectedBasis(uint32 c) noexcept {
    const Double3 viewRight = ProbeVector(c, 0, 0);
    const Double3 viewUp = ProbeVector(c, 3, 0);
    const Double3 planeFacing = ProbeVector(c, 6, 0);
    const Double3 toCamera = Scale(ProbeVector(c, 9, 0), -1024.0);
    const Double3 customFacing = ProbeVector(c, 12, 0);
    const Double3 customAlignment = ProbeVector(c, 15, 0);
    const Double3 velocity = ProbeVector(c, 18, 0);
    const Double3 cameraDirection = Normalize(toCamera);
    const Double3 worldUp = {0.0, 0.0, 1.0};
    const uint32 alignment = c % AlignmentCount;
    const uint32 facing = (c / AlignmentCount) % FacingCount;

    SpriteBasis basis;
    if (alignment != ParticleSpriteAlignmentUnaligned) {
        const Double3 axis =
            alignment == ParticleSpriteAlignmentVelocity ? velocity : customAlignment;
        const bool custom = facing == ParticleSpriteFacingCustomVector;
        const Double3 normal = custom ? customFacing : cameraDirection;
        basis.right = CrossDirection(normal, axis, basis.condition);
        basis.up = custom ? Cross(normal, basis.right) : Negate(axis);
    } else {
        switch (facing) {
        case ParticleSpriteFacingCameraPlane:
            basis.right = CrossDirection(planeFacing, viewUp, basis.condition);
            basis.up = Cross(planeFacing, basis.right);
            break;
        case ParticleSpriteFacingCustomVector:
            basis.right = CrossDirection(customFacing, viewUp, basis.condition);
            basis.up = Cross(customFacing, basis.right);
            break;
        case ParticleSpriteFacingCameraPosition:
            basis.right = CrossDirection(cameraDirection, worldUp, basis.condition);
            basis.up = Cross(cameraDirection, basis.right);
            break;
        case ParticleSpriteFacingCameraDistanceBlend: {
            const double inverseRange = static_cast<double>(ProbeUnit(c, 22, 0)) *
                                        static_cast<double>(ProbePowerOfTwo(-20));
            const double raw =
                Dot(toCamera, toCamera) * inverseRange - static_cast<double>(ProbeUnit(c, 23, 0));
            const double weight = raw < 0.0 ? 0.0 : raw > 1.0 ? 1.0 : raw;
            const Double3 nearRight = Cross(cameraDirection, worldUp);
            basis.right = Mix(nearRight, viewRight, weight);
            basis.up = Mix(Cross(cameraDirection, nearRight), Negate(viewUp), weight);
            break;
        }

        default:
            basis.right = viewRight;
            basis.up = Negate(viewUp);
            break;
        }
    }

    const double rotation = static_cast<double>(ProbeSigned(c, 21, 2, 0));
    const double sine = sin(rotation);
    const double cosine = cos(rotation);
    SpriteBasis rotated;
    rotated.right = Add(Scale(basis.up, sine), Scale(basis.right, cosine));
    rotated.up = Subtract(Scale(basis.up, cosine), Scale(basis.right, sine));
    rotated.condition = basis.condition;
    return rotated;
}

struct SpriteCorner {
    uint32 cutoutVertex = 0;
    uint32 frame = 0;
    double subUvs[4] = {};
    double texturing[2] = {};
    double shape[2] = {};
    Double3 offset;
};

SpriteCorner ExpectedCorner(uint32 c) noexcept {
    const uint32 grid = ProbeBits(c, 24, 0);
    const uint32 columns = 1u + (grid & 7u);
    const uint32 rows = 1u + ((grid >> 3) & 7u);
    const double subImage = c % 3u == 0u ? static_cast<double>((grid >> 8) & 127u)
                                         : static_cast<double>(ProbeSigned(c, 25, 6, 0));
    SpriteCorner result;
    result.frame = static_cast<uint32>(subImage < 0.0 ? 0.0 : subImage) % (columns * rows);
    for (uint32 frame = 0; frame < 2; ++frame) {
        const double middle = floor(subImage) + 0.5 + static_cast<double>(frame);
        const double column = floor(fmod(middle, static_cast<double>(columns)));
        const double row = floor(middle / static_cast<double>(columns));
        result.subUvs[frame * 2u] = (column + static_cast<double>(ProbeUnit(c, 26, 0))) / columns;
        result.subUvs[frame * 2u + 1u] = (row + static_cast<double>(ProbeUnit(c, 27, 0))) / rows;
    }

    const uint32 vertexId = (grid >> 16) & 15u;
    const uint32 cutoutVertices = (grid & 0x8000u) != 0 ? 8u : 4u;
    // 사각형 정점 (0,0)·(0,1)·(1,1)·(1,0)이다.
    constexpr double QuadX[] = {0.0, 0.0, 1.0, 1.0};
    constexpr double QuadY[] = {0.0, 1.0, 1.0, 0.0};
    const double corner[2] = {QuadX[vertexId & 3u], QuadY[vertexId & 3u]};
    const Double3 axes[2] = {ProbeVector(c, 0, 0), ProbeVector(c, 3, 0)};
    bool flipped[2] = {};
    for (uint32 axis = 0; axis < 2; ++axis) {
        const bool zeroSize = axis == 0 && (c & 7u) == 0;
        const double size = zeroSize ? 0.0 : static_cast<double>(ProbeSigned(c, 28u + axis, 4, 0));
        const double uvScale = static_cast<double>(ProbeSigned(c, 30u + axis, 1, 0));
        const double sizeSign = size >= 0.0 ? 1.0 : -1.0;
        flipped[axis] = (size < 0.0) != (uvScale < 0.0);
        result.texturing[axis] = 0.5 + (corner[axis] - 0.5) * uvScale * sizeSign;
        const double shape = static_cast<double>(ProbeUnit(c, 32u + axis, 0));
        result.shape[axis] = flipped[axis] ? 1.0 - shape : shape;
        const double pivot = static_cast<double>(ProbeUnit(c, 34u + axis, 0));
        result.offset = Add(result.offset, Scale(axes[axis], fabs(size) * (corner[axis] - pivot)));
    }

    const uint32 cutoutVertex = vertexId % cutoutVertices;
    result.cutoutVertex =
        flipped[0] != flipped[1] ? cutoutVertices - 1u - cutoutVertex : cutoutVertex;
    return result;
}

// 값 묶음 하나의 가장 나쁜 오차다.
struct SpriteErrors {
    double worst = 0.0;
    uint32 failures = 0;
    uint32 worstCase = 0;
};

void Compare(SpriteErrors& errors, uint32 c, uint32 word, double expected, double limit) noexcept {
    const double error = fabs(static_cast<double>(BitsToFloat(word)) - expected);
    // NaN도 실패로 센다.
    if (!(error <= limit)) {
        ++errors.failures;
    }

    if (!(error <= errors.worst)) {
        errors.worst = error;
        errors.worstCase = c;
    }
}

void Report(ProbeContext& context, const char* label, const SpriteErrors& errors) noexcept {
    char detail[160];
    snprintf(detail, sizeof(detail),
             "%u cases, %u values over the limit, worst error %.3g (case %u)", SpriteCases,
             errors.failures, errors.worst, errors.worstCase);
    ReportProbe(context, label, errors.failures == 0, detail);
}

void CheckSpriteRecords(ProbeContext& context, const Array<uint32>& words) noexcept {
    // 외적·정규화·보간의 상대 오차와, 회전의 sin·cos 절대 오차(8.3절)다.
    constexpr double BasisRelative = 12.0 * FloatUlp;
    constexpr double UvLimit = 1.0e-5;
    constexpr double OffsetLimit = 1.0e-4;
    SpriteErrors basisErrors;
    SpriteErrors uvErrors;
    SpriteErrors offsetErrors;
    uint32 numberErrors = 0;
    for (uint32 c = 0; c < SpriteCases; ++c) {
        const uint32* const record = words.Data() + static_cast<usize>(c) * WordsPerCase;
        const SpriteBasis basis = ExpectedBasis(c);
        const SpriteCorner corner = ExpectedCorner(c);
        const double length = Length(basis.right) + Length(basis.up);
        const double basisLimit =
            length * (2.0 * SpecTrigAbsolute + BasisRelative * basis.condition) + 1.0e-6;
        const double right[] = {basis.right.x, basis.right.y, basis.right.z};
        const double up[] = {basis.up.x, basis.up.y, basis.up.z};
        const double offset[] = {corner.offset.x, corner.offset.y, corner.offset.z};
        for (uint32 axis = 0; axis < 3; ++axis) {
            Compare(basisErrors, c, record[axis], right[axis], basisLimit);
            Compare(basisErrors, c, record[4u + axis], up[axis], basisLimit);
            Compare(offsetErrors, c, record[16u + axis], offset[axis], OffsetLimit);
        }

        for (uint32 channel = 0; channel < 4; ++channel) {
            // 음수·큰 프레임의 UV는 100을 넘을 수 있어 상대 오차도 둔다.
            const double limit = UvLimit * (1.0 + fabs(corner.subUvs[channel]));
            Compare(uvErrors, c, record[8u + channel], corner.subUvs[channel], limit);
        }

        for (uint32 axis = 0; axis < 2; ++axis) {
            Compare(uvErrors, c, record[12u + axis], corner.texturing[axis], UvLimit);
            Compare(uvErrors, c, record[14u + axis], corner.shape[axis], UvLimit);
        }

        numberErrors += record[3] == (corner.cutoutVertex | (corner.frame << 8)) ? 0u : 1u;
    }

    Report(context, "ParticleSprite.Basis", basisErrors);
    Report(context, "ParticleSprite.Uv", uvErrors);
    Report(context, "ParticleSprite.CornerOffset", offsetErrors);
    char detail[96];
    snprintf(detail, sizeof(detail), "%u cases, %u wrong cutout vertices or frames", SpriteCases,
             numberErrors);
    ReportProbe(context, "ParticleSprite.Numbers", numberErrors == 0, detail);
}

} // namespace

void RunParticleSpriteProbes(ProbeContext& context, Device& device) noexcept {
    auto pipeline = ComputePipeline(device, shaders::ParticleSpriteProbe, 0, "ProbeRecords");
    if (!pipeline) {
        ReportProbe(context, "ParticleSprite.Basis", false, "pipeline creation failed");
        PrintDeviceError(device);
        return;
    }

    constexpr uint32 RecordBytes = WordsPerRecord * sizeof(uint32);
    StorageBuffer records;
    Array<uint32> words(context.allocator);
    bool ok = CreateStorage(device, context.allocator, SpriteCases * RecordsPerCase * RecordBytes,
                            RecordBytes, false, records);
    auto frame = ok ? device.BeginPass(PassDesc{})
                    : Result<CommandContext*>::Failure(ErrorCode::OutOfMemory);
    if (frame) {
        ProbeConstants constants;
        constants.control.y = SpriteCases;
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline.Value());
        commands.SetWritableBufferView(0, records.view);
        ok = commands.SetDrawConstants(ConstantBytes(constants)).IsOk();
        commands.Dispatch(SpriteCases / SpriteGroupThreads);
        ok = device.EndFrame().IsOk() && ok &&
             ReadWords(device, records.buffer, words,
                       static_cast<usize>(SpriteCases) * WordsPerCase);
    } else {
        ok = false;
    }

    Release(device, records);
    device.Retire(pipeline.Value());
    if (!ok) {
        ReportProbe(context, "ParticleSprite.Basis", false, "dispatch or readback failed");
        PrintDeviceError(device);
        return;
    }

    CheckSpriteRecords(context, words);
}

} // namespace sandbox::engine_shaders
