#include <Plume/PlumeRibbonGeneration.h>

#include <Core/Algorithms.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeRibbonGenerationConfig.h>
#include <Plume/PlumeRibbonGenerationInput.h>
#include <Plume/PlumeRibbonLayout.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <Plume/PlumeRibbonTessellationSettings.h>
#include <Plume/PlumeRibbonTessellationSmoothing.h>
#include <Plume/PlumeRibbonUvSettings.h>
#include <Plume/PlumeRibbonVertexData.h>

// Ribbon 설정 둘과 CPU 정점 자료다(UE NiagaraRendererRibbons.cpp InitializeTessellation·
// FNiagaraRibbonGenerationConfig·GenerateVertexBufferCPU·GenerateVertexBufferForRibbonPart·
// CalculateUVScaleAndOffsets — Docs/Design/Plume/10-Renderers/10.15-Pu7bRibbonVertexData.ko.md
// 10.15.4–10.15.7절).
namespace rocks {

namespace {

constexpr uint32 GenPositionComponents = 3;
constexpr uint32 GenFullIdComponents = 2;
constexpr int32 GenMinParticles = 2;
// UE AcosFast 계수(Eberly 1차 다항식).
constexpr float GenAcosSlope = -0.156583f;
// FullId 성분(부호 있는 int32)을 부호 없는 키로 옮겨 차례를 지키는 bit다.
constexpr uint32 GenSignFlip = 0x80000000u;
constexpr uint32 GenKeyShift = 32;
constexpr float GenReflectScale = 2.0f;
// UE InitializeTessellation: (0, 1)도의 최소 각은 1도로 올린다.
constexpr float TessellationMinAngleFloorDegrees = 1.0f;

// 열 하나를 읽는다(half 열은 float로 바꾼다).
float GenRead(const ParticleBuffer& particles, const PlumeRendererColumn& column, uint32 component,
              uint32 row) noexcept {
    if (column.half) {
        return platform::PlatformMath::HalfToFloat(
            particles.HalfComponent(column.column + component)[row]);
    }

    return particles.FloatComponent(column.column + component)[row];
}

float GenReadOr(const ParticleBuffer& particles, const PlumeRendererColumn& column, uint32 row,
                float fallback) noexcept {
    return column.Found() ? GenRead(particles, column, 0, row) : fallback;
}

Vec3 GenPosition(const ParticleBuffer& particles, const PlumeRendererColumn& column,
                 uint32 row) noexcept {
    return Vec3(GenRead(particles, column, 0, row), GenRead(particles, column, 1, row),
                GenRead(particles, column, 2, row));
}

// 열 번호가 버퍼 안인가(찾지 못한 열은 늘 참).
bool GenColumnFits(const ParticleBuffer& particles, const PlumeRendererColumn& column,
                   uint32 components) noexcept {
    if (!column.Found()) {
        return true;
    }

    const usize available =
        column.half ? particles.HalfColumns().Size() : particles.FloatColumns().Size();
    return static_cast<usize>(column.column) + components <= available;
}

bool GenIntColumnFits(const ParticleBuffer& particles, uint32 column, uint32 components) noexcept {
    return column == PlumeNoColumn ||
           static_cast<usize>(column) + components <= particles.Int32Columns().Size();
}

// UE FVector3f::GetSafeNormal(SMALL_NUMBER).
Vec3 GenSafeNormal(const Vec3& value) noexcept {
    const float squared = value.LengthSquared();
    if (squared == 1.0f) {
        return value;
    }

    if (squared < PlumeRibbonSmallNumber) {
        return Vec3(0.0f, 0.0f, 0.0f);
    }

    return value * (1.0f / math::Sqrt(squared));
}

// 반사: 2·dot(t, n)·t − n(UE 끝 접선 — xyz만).
void GenReflect(Vec4& tangent, const Vec4& neighbor) noexcept {
    const Vec3 t(tangent.x, tangent.y, tangent.z);
    const Vec3 n(neighbor.x, neighbor.y, neighbor.z);
    const Vec3 reflected = t * (GenReflectScale * Dot(t, n)) - n;
    tangent.x = reflected.x;
    tangent.y = reflected.y;
    tangent.z = reflected.z;
}

// 앞·뒤 가장자리 비율이다(UE CalculateUVScaleAndOffsets 앞부분).
float GenLeadingOffset(PlumeRibbonUvEdgeMode mode, float firstAge, float secondAge) noexcept {
    if (mode != PlumeRibbonUvEdgeMode::SmoothTransition) {
        return 0.0f;
    }

    const float step = secondAge - firstAge;
    const float offset = firstAge < step ? step - firstAge : 0.0f;
    return step > 0.0f ? offset / step : 0.0f;
}

float GenTrailingOffset(PlumeRibbonUvEdgeMode mode, float secondToLastAge, float lastAge) noexcept {
    if (mode != PlumeRibbonUvEdgeMode::SmoothTransition) {
        return 0.0f;
    }

    const float step = lastAge - secondToLastAge;
    const float offset = 1.0f - lastAge < step ? step - (1.0f - lastAge) : 0.0f;
    return step > 0.0f ? offset / step : 0.0f;
}

struct GenUvInputs {
    const PlumeRibbonUvSettings* settings = nullptr;
    float lead = 0.0f;
    float trail = 0.0f;
    float segments = 0.0f;
    float length = 0.0f;
    float secondDistance = 0.0f;
    float lastStep = 0.0f;
};

// 분포 모드 표(10.15.6절). 분모가 정확히 0이면 가장자리 비율 0으로 다시 계산한다(PUD227).
PlumeRibbonUvParams GenUv(const GenUvInputs& in) noexcept {
    const PlumeRibbonUvSettings& uv = *in.settings;
    float scale = 1.0f;
    float offset = 0.0f;
    float distribution = 0.0f;
    switch (uv.distributionMode) {
    case PlumeRibbonUvDistributionMode::ScaledUniformly: {
        float lead = in.lead;
        float available = in.segments - (in.lead + in.trail);
        if (available == 0.0f) {
            lead = 0.0f;
            available = in.segments;
        }

        scale = in.segments / available;
        offset = -((lead / in.segments) * scale);
        distribution = 1.0f / in.segments;
        break;
    }
    case PlumeRibbonUvDistributionMode::ScaledUsingRibbonSegmentLength: {
        float leading = in.secondDistance * in.lead;
        float available = in.length - (leading + in.lastStep * in.trail);
        if (available == 0.0f) {
            leading = 0.0f;
            available = in.length;
        }

        scale = in.length / available;
        offset = -((leading / in.length) * scale);
        distribution = 1.0f / in.length;
        break;
    }
    case PlumeRibbonUvDistributionMode::TiledOverRibbonLength:
        if (uv.tilingLength != 0.0f) {
            scale = in.length / uv.tilingLength;
            offset = -((in.secondDistance * in.lead) / uv.tilingLength);
        }

        distribution = 1.0f / in.length;
        break;
    case PlumeRibbonUvDistributionMode::TiledFromStartOverRibbonLength:
        if (uv.tilingLength != 0.0f) {
            scale = in.length / uv.tilingLength;
        }

        distribution = 1.0f / in.length;
        break;
    }

    PlumeRibbonUvParams params;
    params.scale = static_cast<float>(static_cast<double>(scale) * uv.scale.x);
    params.offset = static_cast<float>(static_cast<double>(offset) * uv.scale.x + uv.offset.x);
    params.distributionScaler = distribution;
    return params;
}

PlumeRibbonUvParams GenIdentityUv() noexcept {
    PlumeRibbonUvParams params;
    params.scale = 1.0f;
    params.offset = 0.0f;
    params.distributionScaler = 1.0f;
    return params;
}

} // namespace

// PlumeRibbonVertexData의 임시 배열을 쓰는 생성기다(PlumeRibbonVertexData가 friend로 둔다).
struct PlumeRibbonGenerator {
    const PlumeRibbonGenerationInput& input;
    PlumeRibbonVertexData& out;
    PlumeRendererColumn position;
    PlumeRendererColumn age;
    PlumeRendererColumn width;
    PlumeRendererColumn twist;
    bool automatic = false;
    bool twistStats = false;

    // 잇기 순서 비교: Float 오름차순(NaN 맨 뒤), Int 내림차순, 같으면 입자 번호(PUD222).
    bool LinkBefore(uint32 a, uint32 b) const noexcept {
        const PlumeRibbonLayout& layout = input.layout;
        if (layout.LinkOrderKind() == PlumeRibbonLinkOrderKind::Float) {
            const float va = GenRead(input.particles, layout.LinkOrder(), 0, a);
            const float vb = GenRead(input.particles, layout.LinkOrder(), 0, b);
            const bool nanA = math::IsNaN(va);
            const bool nanB = math::IsNaN(vb);
            if (nanA != nanB) {
                return nanB;
            }

            if (!nanA && va != vb) {
                return va < vb;
            }

            return a < b;
        }

        const int32* order = input.particles.Int32Component(layout.LinkOrder().column);
        if (order[a] != order[b]) {
            return order[a] > order[b];
        }

        return a < b;
    }

    // 리본 번호 키다(Int는 uint32 비교 — UE IDType, FullId는 부호 있는 성분 둘의 사전식).
    uint64 RibbonKey(uint32 row) const noexcept {
        const uint32 column = input.layout.RibbonIdColumn();
        const uint32 first = static_cast<uint32>(input.particles.Int32Component(column)[row]);
        if (input.layout.RibbonIdKind() == PlumeRibbonIdKind::Int) {
            return first;
        }

        const uint32 second = static_cast<uint32>(input.particles.Int32Component(column + 1)[row]);
        return (static_cast<uint64>(first ^ GenSignFlip) << GenKeyShift) | (second ^ GenSignFlip);
    }

    void SortRange(usize begin, usize end) noexcept {
        Span<uint32> range = out.scratchOrder_.View().Slice(begin, end - begin);
        algo::Sort(range, [this](uint32 a, uint32 b) noexcept { return LinkBefore(a, b); });
    }

    Result<void> Push(uint32 particle, const Vec3& tangent, float distance,
                      uint32 ribbon) noexcept {
        if (auto pushed = out.sortedIndices.TryPushBack(particle); !pushed) {
            return pushed;
        }

        if (auto pushed = out.tangentsAndDistances.TryPushBack(Vec4(tangent, distance)); !pushed) {
            return pushed;
        }

        if (input.layout.RibbonIdKind() != PlumeRibbonIdKind::None) {
            return out.ribbonIndices.TryPushBack(ribbon);
        }

        return Result<void>::Success();
    }

    // 리본 하나(UE GenerateVertexBufferForRibbonPart). rows는 순서가 정해진 입자 번호다.
    Result<void> Part(Span<const uint32> rows, uint32 ribbon) noexcept {
        const ParticleBuffer& particles = input.particles;
        const float minLength = input.minSegmentLength;
        const uint32 start = static_cast<uint32>(out.sortedIndices.Size());
        const usize count = rows.Size();
        const Vec3 first = GenPosition(particles, position, rows[0]);
        Vec3 current = first;
        Vec3 last(0.0f, 0.0f, 0.0f);
        float lastSize = 0.0f;
        float lastTwist = 0.0f;
        float lastWidth = 0.0f;
        float total = 0.0f;

        usize c = 1;
        while (c < count) {
            current = GenPosition(particles, position, rows[c]);
            last = current - first;
            lastSize = last.Length();
            if (twistStats) {
                lastTwist = GenRead(particles, twist, 0, rows[c]);
                lastWidth = GenRead(particles, width, 0, rows[c]);
            }

            if (lastSize > minLength) {
                last = last * (1.0f / lastSize);
                if (auto pushed = Push(rows[0], last, 0.0f, ribbon); !pushed) {
                    return pushed;
                }

                break;
            }

            lastSize = 0.0f;
            ++c;
        }

        for (usize next = c + 1; next < count; ++next) {
            const Vec3 nextPosition = GenPosition(particles, position, rows[next]);
            Vec3 e = nextPosition - current;
            const float es = e.Length();
            float nextTwist = 0.0f;
            float nextWidth = 0.0f;
            if (twistStats) {
                nextTwist = GenRead(particles, twist, 0, rows[next]);
                nextWidth = GenRead(particles, width, 0, rows[next]);
            }

            if (es > minLength || next == count - 1) {
                e = e * (1.0f / math::Max(minLength, es));
                const Vec3 tangent = GenSafeNormal(last + e) * (1.0f - input.config.curveTension);
                total += lastSize;
                if (auto pushed = Push(rows[c], tangent, total, ribbon); !pushed) {
                    return pushed;
                }

                out.totalSegmentLength += es;
                if (automatic) {
                    out.averageSegmentLength += es * es;
                    out.averageSegmentAngle += es * PlumeRibbonAcosFast(Dot(last, e));
                    if (twistStats) {
                        out.averageTwistAngle += es * math::Abs(nextTwist - lastTwist);
                        out.averageWidth += es * lastWidth;
                    }
                }

                c = next;
                current = nextPosition;
                last = e;
                lastSize = es;
                lastTwist = nextTwist;
                lastWidth = nextWidth;
            }
        }

        if (lastSize > 0.0f) {
            total += lastSize;
            if (auto pushed = Push(rows[c], last, total, ribbon); !pushed) {
                return pushed;
            }
        }

        const uint32 end = static_cast<uint32>(out.sortedIndices.Size()) - 1;
        if (out.sortedIndices.Size() == start || end == start) {
            return Result<void>::Success();
        }

        const uint32 segmentCount = end - start;
        PlumeRibbonInfo& info = out.ribbons[ribbon];
        const Vec3 head = GenPosition(particles, position, rows[0]);
        const Vec3 tail = GenPosition(particles, position, rows[count - 1]);
        info.startPosition = Vec3d(head.x, head.y, head.z);
        info.endPosition = Vec3d(tail.x, tail.y, tail.z);
        info.firstSegment = static_cast<uint32>(out.segments.Size());
        info.segmentCount = segmentCount;
        Vec4* tangents = out.tangentsAndDistances.View().Data();
        if (segmentCount > 1) {
            GenReflect(tangents[start], tangents[start + 1]);
            GenReflect(tangents[end], tangents[end - 1]);
        }

        for (uint32 segment = start; segment < end; ++segment) {
            if (auto pushed = out.segments.TryPushBack(segment); !pushed) {
                return pushed;
            }
        }

        GenUvInputs uv;
        uv.segments = static_cast<float>(segmentCount);
        uv.length = total;
        uv.secondDistance = tangents[start + 1].w;
        uv.lastStep = tangents[end].w - tangents[end - 1].w;
        const uint32* sorted = out.sortedIndices.View().Data();
        const float firstAge = GenReadOr(particles, age, sorted[start], 0.0f);
        const float secondAge = GenReadOr(particles, age, sorted[start + 1], 0.0f);
        const float secondToLastAge = GenReadOr(particles, age, sorted[end - 1], 0.0f);
        const float lastAge = GenReadOr(particles, age, sorted[end], 0.0f);
        const auto channel = [&](const PlumeRibbonUvSettings& settings,
                                 bool custom) noexcept -> PlumeRibbonUvParams {
            if (custom) {
                return GenIdentityUv();
            }

            uv.settings = &settings;
            uv.lead = GenLeadingOffset(settings.leadingEdgeMode, firstAge, secondAge);
            uv.trail = GenTrailingOffset(settings.trailingEdgeMode, secondToLastAge, lastAge);
            return GenUv(uv);
        };

        info.uv0 = channel(input.uv0, input.config.hasCustomU0);
        info.uv1 = channel(input.uv1, input.config.hasCustomU1);
        info.firstSorted = start;
        info.lastSorted = end;
        return Result<void>::Success();
    }

    Result<void> Run() noexcept {
        const uint32 total = static_cast<uint32>(input.particles.InstanceCount());
        Array<uint32>& order = out.scratchOrder_;
        if (auto reserved = order.TryReserve(total); !reserved) {
            return reserved;
        }

        for (uint32 row = 0; row < total; ++row) {
            (void)order.TryPushBack(row);
        }

        if (input.layout.RibbonIdKind() == PlumeRibbonIdKind::None) {
            if (auto reserved = Reserve(total, 1); !reserved) {
                return reserved;
            }

            if (auto added = out.ribbons.TryPushBack(PlumeRibbonInfo()); !added) {
                return added;
            }

            SortRange(0, total);
            return Part(order.View(), 0);
        }

        Array<uint64>& keys = out.scratchKeys_;
        if (auto resized = keys.TryResize(total); !resized) {
            return resized;
        }

        for (uint32 row = 0; row < total; ++row) {
            keys[row] = RibbonKey(row);
        }

        // 리본 번호 오름차순, 같은 리본 안은 입자 번호 순(UE KeySort·FindOrAdd 차례).
        algo::Sort(order.View(), [&keys](uint32 a, uint32 b) noexcept {
            return keys[a] != keys[b] ? keys[a] < keys[b] : a < b;
        });

        uint32 ribbons = 0;
        for (uint32 index = 0; index < total; ++index) {
            if (index == 0 || keys[order[index]] != keys[order[index - 1]]) {
                ++ribbons;
            }
        }

        if (auto reserved = Reserve(total, ribbons); !reserved) {
            return reserved;
        }

        if (auto resized = out.ribbons.TryResize(ribbons); !resized) {
            return resized;
        }

        uint32 ribbon = 0;
        usize begin = 0;
        for (usize index = 1; index <= total; ++index) {
            if (index == total || keys[order[index]] != keys[order[begin]]) {
                SortRange(begin, index);
                if (auto made = Part(order.View().Slice(begin, index - begin), ribbon); !made) {
                    return made;
                }

                ++ribbon;
                begin = index;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Reserve(uint32 particles, uint32 ribbons) noexcept {
        const usize capacity = static_cast<usize>(particles) + ribbons;
        if (auto reserved = out.sortedIndices.TryReserve(capacity); !reserved) {
            return reserved;
        }

        if (auto reserved = out.tangentsAndDistances.TryReserve(capacity); !reserved) {
            return reserved;
        }

        if (auto reserved = out.segments.TryReserve(capacity); !reserved) {
            return reserved;
        }

        if (input.layout.RibbonIdKind() != PlumeRibbonIdKind::None) {
            return out.ribbonIndices.TryReserve(capacity);
        }

        return Result<void>::Success();
    }
};

Result<bool> PlumeGenerateRibbonVertexData(const PlumeRibbonGenerationInput& input,
                                           PlumeRibbonVertexData& out) noexcept {
    out.Clear();
    if (!(input.minSegmentLength > 0.0f)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const PlumeRibbonLayout& layout = input.layout;
    const ParticleBuffer& particles = input.particles;
    const PlumeRendererColumn& position = layout.Column(PlumeRibbonLayoutSlot::Position);
    const PlumeRendererColumn& age = layout.Column(PlumeRibbonLayoutSlot::NormalizedAge);
    const PlumeRendererColumn& width = layout.Column(PlumeRibbonLayoutSlot::Width);
    const PlumeRendererColumn& twist = layout.Column(PlumeRibbonLayoutSlot::Twist);
    const bool linkFloat = layout.LinkOrderKind() == PlumeRibbonLinkOrderKind::Float;
    const bool linkInt = layout.LinkOrderKind() == PlumeRibbonLinkOrderKind::Int;
    const uint32 idComponents =
        layout.RibbonIdKind() == PlumeRibbonIdKind::FullId ? GenFullIdComponents : 1;
    const bool fits = GenColumnFits(particles, position, GenPositionComponents) &&
                      GenColumnFits(particles, age, 1) && GenColumnFits(particles, width, 1) &&
                      GenColumnFits(particles, twist, 1) &&
                      (!linkFloat || GenColumnFits(particles, layout.LinkOrder(), 1)) &&
                      (!linkInt || GenIntColumnFits(particles, layout.LinkOrder().column, 1)) &&
                      (layout.RibbonIdKind() == PlumeRibbonIdKind::None ||
                       GenIntColumnFits(particles, layout.RibbonIdColumn(), idComponents));
    if (!fits) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (!position.Found() || layout.LinkOrderKind() == PlumeRibbonLinkOrderKind::None ||
        particles.InstanceCount() < GenMinParticles) {
        return Result<bool>::Success(false);
    }

    // 리본 번호 종류와 비틀림 열은 layout에서 정한다(다른 layout으로 만든 설정이 와도 없는 열을
    // 읽지 않는다).
    const bool automatic = input.config.wantsAutomaticTessellation;
    const bool twistStats = automatic && twist.Found() && width.Found();
    PlumeRibbonGenerator generator{input, out, position, age, width, twist, automatic, twistStats};
    if (auto made = generator.Run(); !made) {
        out.Clear();
        return Result<bool>::Failure(made.Error());
    }

    return Result<bool>::Success(true);
}

PlumeRibbonTessellationSettings
PlumeMakeRibbonTessellationSettings(const PlumeRibbonRendererProperties& ribbon) noexcept {
    PlumeRibbonTessellationSettings settings;
    settings.mode = ribbon.tessellationMode;
    settings.customFactor = ribbon.tessellationFactor;
    settings.useConstantFactor = ribbon.useConstantFactor;
    const float degrees = ribbon.tessellationAngle > 0.0f &&
                                  ribbon.tessellationAngle < TessellationMinAngleFloorDegrees
                              ? TessellationMinAngleFloorDegrees
                              : ribbon.tessellationAngle;
    settings.minAngleRadians = math::DegreesToRadians(degrees);
    settings.screenSpace = ribbon.screenSpaceTessellation;
    return settings;
}

PlumeRibbonGenerationConfig
PlumeMakeRibbonGenerationConfig(const PlumeRibbonRendererProperties& ribbon,
                                const PlumeRibbonLayout& layout) noexcept {
    PlumeRibbonGenerationConfig config;
    config.materialParamValidMask = layout.MaterialParamValidMask();
    config.curveTension = math::Min(ribbon.curveTension, PlumeRibbonMaxCurveTension);
    config.maxNumRibbons = ribbon.maxNumRibbons;
    config.ribbonIdKind = layout.RibbonIdKind();
    config.hasTwist = layout.Column(PlumeRibbonLayoutSlot::Twist).Found() &&
                      layout.Column(PlumeRibbonLayoutSlot::Width).Found();
    config.hasCustomU0 = ribbon.uv0Settings.enablePerParticleUOverride && layout.U0OverrideBound();
    config.hasCustomU1 = ribbon.uv1Settings.enablePerParticleUOverride && layout.U1OverrideBound();
    config.wantsConstantTessellation =
        ribbon.tessellationMode == PlumeRibbonTessellationMode::Custom && ribbon.useConstantFactor;
    config.wantsAutomaticTessellation =
        ribbon.tessellationMode != PlumeRibbonTessellationMode::Disabled &&
        !config.wantsConstantTessellation;
    config.preciseMotionVectors = layout.PreciseMotionVectors();
    return config;
}

void PlumeUpdateRibbonTessellationSmoothing(PlumeRibbonVertexData& data, bool hasTwist,
                                            PlumeRibbonTessellationSmoothing& smoothing) noexcept {
    if (!(data.totalSegmentLength > 0.0f)) {
        smoothing = PlumeRibbonTessellationSmoothing();
        return;
    }

    const float total = data.totalSegmentLength;
    const float inverse = 1.0f / math::Max(1.0f, total);
    const float factor = smoothing.totalSegmentLength / (total + smoothing.totalSegmentLength);
    smoothing.totalSegmentLength = total;
    data.averageSegmentAngle *= inverse;
    data.averageSegmentLength *= inverse;
    const float curvature =
        data.averageSegmentLength /
        math::Max(PlumeRibbonSmallNumber, math::Abs(math::Sin(data.averageSegmentAngle)));
    smoothing.angle = math::Lerp(data.averageSegmentAngle,
                                 math::Max(smoothing.angle, data.averageSegmentAngle), factor);
    smoothing.curvature = math::Lerp(curvature, math::Max(smoothing.curvature, curvature), factor);
    if (hasTwist) {
        data.averageTwistAngle *= inverse;
        data.averageWidth *= inverse;
        smoothing.twistAngle =
            math::Lerp(data.averageTwistAngle,
                       math::Max(smoothing.twistAngle, data.averageTwistAngle), factor);
        smoothing.twistCurvature = math::Lerp(
            data.averageWidth, math::Max(smoothing.twistCurvature, data.averageWidth), factor);
    }
}

float PlumeRibbonAcosFast(float x) noexcept {
    const float magnitude = math::Abs(x);
    float result = GenAcosSlope * magnitude + math::HalfPi<float>;
    result *= math::Sqrt(math::Max(0.0f, 1.0f - magnitude));
    return x >= 0.0f ? result : math::Pi<float> - result;
}

} // namespace rocks
