#include <Renderer/VolumetricCloudTrace.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Platform/PlatformMath.h>

// 매질을 점마다 읽는 구름 추적이다(Docs/Design/Ignis 14.13.2절, Docs/Design/Renderer 44.5b절).
namespace rocks::render {

namespace VolumetricCloudTrace_cpp {

constexpr double CentimetersToKilometers = 0.00001;
// 그림자 x² 행진의 끝 허용(UE ShadowT ≤ 1.00001)과 표본 자리(UE 0.5)다.
constexpr float ShadowEnd = 1.00001f;
constexpr double ShadowJitter = 0.5;
// 앞 깊이를 구름으로 보는 투과율(UE 0.99)과 가중 합의 아래 끝이다.
constexpr double NoCloudTransmittance = 0.99;
constexpr double MinWeights = 1.0e-10;
// 광선마다 한 번 읽는 값의 자리(카메라에서 cm)다.
constexpr double RayValueDistanceCm = 1.0;
// 한 번에 다루는 표본·점의 수다.
constexpr uint32 BatchCount = static_cast<uint32>(VolumetricCloudMedium::MaxPoints);
constexpr uint32 NoPoint = NumericLimits<uint32>::Max();
// 이보다 투과율이 적게 줄면 구간 안의 휘도가 거리에 비례한다고 본다.
constexpr double MinSegmentLoss = 1.0e-12;

// HLSL clamp·saturate처럼 NaN은 0이 된다.
double ClampPositive(double value, double maximum) noexcept {
    return value > 0.0 ? math::Min(value, maximum) : 0.0;
}

Vec3d ClampPositive(const Vec3d& value, double maximum) noexcept {
    return Vec3d(ClampPositive(value.x, maximum), ClampPositive(value.y, maximum),
                 ClampPositive(value.z, maximum));
}

Vec3d ExpNegative(const Vec3d& value) noexcept {
    return Vec3d(platform::PlatformMath::Exp(-value.x), platform::PlatformMath::Exp(-value.y),
                 platform::PlatformMath::Exp(-value.z));
}

bool HasPositive(const Vec3d& value) noexcept {
    return value.x > 0.0 || value.y > 0.0 || value.z > 0.0;
}

double MeanOf(const Vec3d& value) noexcept {
    return (value.x + value.y + value.z) / 3.0;
}

double AerialDistance(double weightedDistance, double weights, double tMaxCm) noexcept {
    return weights == 0.0 ? tMaxCm : weightedDistance / math::Max(MinWeights, weights);
}

// 층 안의 상수 매질이다.
class ConstantMedium final : public VolumetricCloudMedium {
public:
    explicit ConstantMedium(const VolumetricCloudLayerReferenceInput& input) noexcept {
        value_.extinction = input.extinction;
        value_.albedo = input.albedo;
        value_.emissive = input.emissive;
        value_.phaseG = input.phaseG;
        value_.phaseG2 = input.phaseG2;
        value_.phaseBlend = input.phaseBlend;
        value_.multiScatteringScattering = input.multiScatteringScattering;
        value_.multiScatteringExtinction = input.multiScatteringExtinction;
        value_.multiScatteringPhase = input.multiScatteringPhase;
    }

    Result<void> Sample(VolumetricCloudMediumUse, Span<const VolumetricCloudMediumPoint>,
                        Span<VolumetricCloudMediumValue> values) noexcept override {
        for (VolumetricCloudMediumValue& value : values) {
            value = value_;
        }

        return Result<void>::Success();
    }

private:
    VolumetricCloudMediumValue value_;
};

// 매질이 있는 주 행진 표본 하나다.
struct Sample {
    // 매질이 있는 자리의 평균 거리와, 칸의 표본 거리(칸을 나누지 않으면 같다)다.
    double distanceCm = 0.0;
    double cellDistanceCm = 0.0;
    Vec3d pointKm;
    double radiusKm = 0.0;
    double normAltitude = 0.0;
    double altitudeInLayerCm = 0.0;
    Vec3d extinction;
    Vec3d albedo;
    Vec3d emissive;
    double ambientOcclusion = 1.0;
    double phases[RenderAtmosphereLightCount] = {};
    // 이 표본에 닿기 전과 구간을 지난 뒤의 광선 투과율이다.
    Vec3d transmittance;
    Vec3d transmittanceAfter;
    // 광원 쪽 Σ(소멸 × Δ)(길이를 곱하기 전)와, 층을 나가서 멈췄는가다.
    Vec3d shadowDepth[RenderAtmosphereLightCount];
    bool isShadowStopped[RenderAtmosphereLightCount] = {};
    // 지면 쪽 광학 깊이와, 지면 기여를 더하는가다.
    Vec3d groundDepth;
    bool hasGround = false;
    bool scatters = false;
};

// 주 행진의 표본 칸 하나다. 매질을 parts 자리에서 읽고, 그 가운데 층 안(또는 밀도를 알아야
// 하는) 자리만 points_의 [firstSlot, firstSlot + slotCount)에 있다.
struct Cell {
    double distanceCm = 0.0;
    uint32 parts = 1;
    uint32 firstSlot = 0;
    uint32 slotCount = 0;
};

// 그림자·지면 점 하나가 어디에 쌓이는가다.
struct SecondaryTarget {
    uint32 sample = 0;
    // 광원 번호이고, RenderAtmosphereLightCount면 지면이다.
    uint32 slot = 0;
    double weight = 0.0;
};

// 광선 하나의 행진이다. 표본을 묶음으로 읽는다: 먼저 묶음의 매질을 읽어 투과율과 멈출 자리를
// 정하고(투과율은 소멸만으로 정해진다), 남은 표본의 그림자·지면 점을 모아 읽은 뒤 휘도를 쌓는다.
// 결과는 표본을 하나씩 행진한 것과 같다.
class March {
public:
    March(const VolumetricCloudTraceInput& input, VolumetricCloudMedium& medium,
          const VolumetricCloudTraceRange& range,
          Array<VolumetricCloudColumnSegment>* segments) noexcept
        : input_(input), medium_(medium), segments_(segments) {
        const VolumetricCloudSampleCounts counts = VolumetricCloudSampleCount(
            range.tMaxCm - range.tMinCm, input.settings,
            static_cast<double>(static_cast<float>(input.sampleCountMax)));
        tracedCount_ = counts.traced;
        column_.isTraced = true;
        column_.stepCm = (range.tMaxCm - range.tMinCm) / static_cast<double>(counts.evaluated);
        column_.jitter = input.jitter;
        column_.tMinCm = range.tMinCm;
        column_.tMaxCm = range.tMaxCm;
        column_.first = segments == nullptr ? 0 : segments->Size();
        stepMeters_ = column_.stepCm * VolumetricCloudCentimetersToMeters;
        skippingRadiusCm_ = VolumetricCloudSkippingRadiusScale *
                            VolumetricCloudEmptySpaceSkippingSliceDepthCm(input.settings);
        skipCount_ = math::Max(input.settings.stepSizeOnZeroConservativeDensity, 1u);
        for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
            cosThetas_[light] = Dot(input.lights[light].toLight, input.direction);
        }
    }

    Result<void> Run() noexcept {
        if (auto read = ReadRayValues(); !read) {
            return read;
        }

        double distanceCm = column_.tMinCm + input_.jitter * column_.stepCm;
        uint32 sample = 0;
        while (sample < tracedCount_ && !isStopped_) {
            if (auto walked = WalkBatch(sample, distanceCm); !walked) {
                return walked;
            }

            if (auto gathered = GatherSecondary(); !gathered) {
                return gathered;
            }

            for (uint32 index = 0; index < sampleCount_; ++index) {
                if (auto shaded = Shade(samples_[index]); !shaded) {
                    return shaded;
                }
            }
        }

        column_.transmittance = transmittance_;
        return Result<void>::Success();
    }

    const VolumetricCloudColumn& Column() const noexcept {
        return column_;
    }

private:
    VolumetricCloudMediumPoint MakePoint(const Vec3d& pointKm, double shadowDistanceCm,
                                         double skippingRadiusCm) const noexcept {
        const VolumetricCloudLayer& layer = input_.layer;
        const double radiusKm = (pointKm - layer.centerKm).Length();
        VolumetricCloudMediumPoint point;
        point.worldCm = pointKm * VolumetricCloudKilometersToCentimeters;
        point.shadowDistanceCm = shadowDistanceCm;
        point.skippingRadiusCm = skippingRadiusCm;
        point.altitudeCm =
            (radiusKm - layer.planetRadiusKm) * VolumetricCloudKilometersToCentimeters;
        point.altitudeInLayerCm =
            (radiusKm - layer.bottomRadiusKm) * VolumetricCloudKilometersToCentimeters;
        point.normAltitude = ClampPositive(
            (radiusKm - layer.bottomRadiusKm) / (layer.topRadiusKm - layer.bottomRadiusKm), 1.0);
        return point;
    }

    static bool IsInLayer(const VolumetricCloudMediumPoint& point) noexcept {
        return point.normAltitude > 0.0 && point.normAltitude < 1.0;
    }

    Result<void> Read(VolumetricCloudMediumUse use, uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            values_[index] = VolumetricCloudMediumValue();
        }

        return medium_.Sample(use, Span<const VolumetricCloudMediumPoint>(points_, count),
                              Span<VolumetricCloudMediumValue>(values_, count));
    }

    double PhaseOf(const VolumetricCloudMediumValue& value, uint32 light) const noexcept {
        return input_.advanced ? VolumetricCloudPhase(cosThetas_[light], value.phaseG,
                                                      value.phaseG2, value.phaseBlend)
                               : VolumetricCloudPhase(0.0, 0.0, 0.0, 0.0);
    }

    // 광선마다 한 번 읽는 값(다중 산란 배율, 표본마다가 아니면 위상)이다. 추적 셰이더처럼 카메라
    // 바로 앞의 점에서 읽는다.
    Result<void> ReadRayValues() noexcept {
        VolumetricCloudMediumValue value;
        if (input_.advanced) {
            const Vec3d pointKm =
                input_.cameraKm + input_.direction * (RayValueDistanceCm * CentimetersToKilometers);
            points_[0] = MakePoint(pointKm, 0.0, skippingRadiusCm_);
            if (auto read = Read(VolumetricCloudMediumUse::RayValues, 1); !read) {
                return read;
            }

            value = values_[0];
            scatteringFactor_ = input_.clampsMultiScattering
                                    ? ClampPositive(value.multiScatteringScattering, 1.0)
                                    : value.multiScatteringScattering;
            extinctionFactor_ = ClampPositive(value.multiScatteringExtinction, 1.0);
            phaseFactor_ = ClampPositive(value.multiScatteringPhase, 1.0);
        }

        for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
            rayPhases_[light] = PhaseOf(value, light);
        }

        return Result<void>::Success();
    }

    // sample번 표본부터 한 묶음의 매질을 읽고 매질이 있는 표본만 samples_에 담는다. sample과
    // distanceCm를 다음 묶음의 처음으로 옮긴다. 가까운 표본은 칸을 나눠 여러 자리에서 읽는다.
    Result<void> WalkBatch(uint32& sample, double& distanceCm) noexcept {
        const uint32 remaining = tracedCount_ - sample;
        // 층 밖의 점은 비어 있다. 다만 밀도 0에서 여러 표본을 건너뛰면 층 밖의 밀도도 자리를
        // 바꾼다.
        const bool readsOutside = input_.hasConservativeDensity && skipCount_ > 1;
        Cell cells[BatchCount];
        uint32 count = 0;
        uint32 pointCount = 0;
        while (count < BatchCount && count < remaining) {
            Cell cell;
            cell.distanceCm = distanceCm;
            cell.parts = VolumetricCloudNearPartCount(distanceCm, column_.stepCm,
                                                      input_.nearSampleSpacingCm);
            if (pointCount + cell.parts > BatchCount) {
                break;
            }

            cell.firstSlot = pointCount;
            for (uint32 part = 0; part < cell.parts; ++part) {
                const double partCm = PartDistance(cell, part);
                const VolumetricCloudMediumPoint point =
                    MakePoint(PointKm(partCm), 0.0, skippingRadiusCm_);
                if (IsInLayer(point) || readsOutside) {
                    points_[pointCount] = point;
                    partDistances_[pointCount] = partCm;
                    ++pointCount;
                }
            }

            cell.slotCount = pointCount - cell.firstSlot;
            cells[count] = cell;
            ++count;
            distanceCm += column_.stepCm;
        }

        sampleCount_ = 0;
        if (pointCount > 0) {
            if (auto read = Read(VolumetricCloudMediumUse::Full, pointCount); !read) {
                return read;
            }
        }

        uint32 index = 0;
        while (index < count && !isStopped_) {
            uint32 advance = 1;
            const Cell& cell = cells[index];
            if (cell.slotCount > 0) {
                if (IsEmpty(cell)) {
                    advance = math::Min(skipCount_, tracedCount_ - sample - index);
                } else {
                    Keep(cell);
                }
            }

            index += advance;
        }

        // 건너뛰기가 묶음을 넘었으면 거리도 그만큼 간다.
        if (index > count) {
            distanceCm += static_cast<double>(index - count) * column_.stepCm;
        }

        sample += index;
        return Result<void>::Success();
    }

    Vec3d PointKm(double distanceCm) const noexcept {
        return input_.cameraKm + input_.direction * (distanceCm * CentimetersToKilometers);
    }

    // 칸의 part번째 자리다. 자리마다 칸 안의 표본과 같은 jitter만큼 들어간다.
    double PartDistance(const Cell& cell, uint32 part) const noexcept {
        if (cell.parts == 1) {
            return cell.distanceCm;
        }

        const double start = cell.distanceCm - input_.jitter * column_.stepCm;
        return start + (static_cast<double>(part) + input_.jitter) * column_.stepCm /
                           static_cast<double>(cell.parts);
    }

    // 읽은 자리의 보수 밀도가 모두 0인가다. 층 밖이라 읽지 않은 자리가 있으면 거짓이다.
    bool IsEmpty(const Cell& cell) const noexcept {
        bool isEmpty = cell.slotCount == cell.parts;
        for (uint32 slot = cell.firstSlot; slot < cell.firstSlot + cell.slotCount; ++slot) {
            isEmpty = isEmpty && !(values_[slot].conservativeDensity > 0.0);
        }

        return isEmpty;
    }

    // 칸에서 읽은 자리를 표본 하나로 모은다. 소멸과 발광은 칸 전체의 평균이고, 나머지는 소멸로
    // 가중한 평균이다. 자리가 하나면 그 값 그대로다. 층 안에 매질이 없으면 담지 않는다.
    void Keep(const Cell& cell) noexcept {
        Sample sample;
        sample.cellDistanceCm = cell.distanceCm;
        sample.distanceCm = cell.distanceCm;
        sample.ambientOcclusion = 0.0;
        double total = 0.0;
        bool hasMedium = false;
        for (uint32 slot = cell.firstSlot; slot < cell.firstSlot + cell.slotCount; ++slot) {
            const VolumetricCloudMediumPoint& point = points_[slot];
            const VolumetricCloudMediumValue& value = values_[slot];
            if (!(value.conservativeDensity > 0.0) || !IsInLayer(point)) {
                continue;
            }

            const Vec3d extinction = ClampPositive(value.extinction, VolumetricCloudMaxCoefficient);
            const double weight = math::Max(extinction.x, math::Max(extinction.y, extinction.z));
            total += weight;
            const double first = hasMedium ? 0.0 : 1.0;
            const double share = total > 0.0 ? weight / total : first;
            hasMedium = true;
            sample.extinction += extinction;
            sample.emissive += ClampPositive(value.emissive, VolumetricCloudMaxCoefficient);
            sample.albedo += (ClampPositive(value.albedo, 1.0) - sample.albedo) * share;
            sample.ambientOcclusion += (value.ambientOcclusion - sample.ambientOcclusion) * share;
            sample.normAltitude += (point.normAltitude - sample.normAltitude) * share;
            sample.altitudeInLayerCm +=
                (point.altitudeInLayerCm - sample.altitudeInLayerCm) * share;
            sample.distanceCm += (partDistances_[slot] - sample.distanceCm) * share;
            for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
                sample.phases[light] += (PhaseOf(value, light) - sample.phases[light]) * share;
            }
        }

        if (!hasMedium) {
            return;
        }

        const double parts = static_cast<double>(cell.parts);
        sample.extinction = sample.extinction * (1.0 / parts);
        sample.emissive = sample.emissive * (1.0 / parts);
        sample.pointKm = PointKm(sample.distanceCm);
        sample.radiusKm = (sample.pointKm - input_.layer.centerKm).Length();
        if (!input_.perSamplePhase) {
            for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
                sample.phases[light] = rayPhases_[light];
            }
        }

        sample.transmittance = transmittance_;
        sample.scatters = HasPositive(sample.albedo * sample.extinction);
        const double brightest =
            math::Max(transmittance_.x, math::Max(transmittance_.y, transmittance_.z));
        sample.hasGround = input_.groundContribution && sample.scatters &&
                           brightest > VolumetricCloudGroundMinTransmittance;
        transmittance_ = transmittance_ * SegmentTransmittance(sample.extinction);
        sample.transmittanceAfter = transmittance_;
        const double threshold = input_.stopTracingTransmittanceThreshold;
        isStopped_ = transmittance_.x < threshold && transmittance_.y < threshold &&
                     transmittance_.z < threshold;
        samples_[sampleCount_] = sample;
        ++sampleCount_;
    }

    static Vec3d SafeExtinction(const Vec3d& extinction) noexcept {
        return Vec3d(math::Max(VolumetricCloudSafeExtinction, extinction.x),
                     math::Max(VolumetricCloudSafeExtinction, extinction.y),
                     math::Max(VolumetricCloudSafeExtinction, extinction.z));
    }

    Vec3d SegmentTransmittance(const Vec3d& extinction) const noexcept {
        return ExpNegative(SafeExtinction(extinction) * stepMeters_);
    }

    // samples_의 그림자·지면 점을 모아 읽는다.
    Result<void> GatherSecondary() noexcept {
        for (uint32 index = 0; index < sampleCount_; ++index) {
            if (!samples_[index].scatters) {
                continue;
            }

            if (input_.lightTransmittance == VolumetricCloudLightTransmittance::RayMarch) {
                for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
                    if (auto added = AddShadowPoints(index, light); !added) {
                        return added;
                    }
                }
            }

            if (samples_[index].hasGround) {
                if (auto added = AddGroundPoints(index); !added) {
                    return added;
                }
            }
        }

        return FlushSecondary();
    }

    // 광원 쪽 x² 분포의 점이다. 층을 나가면 멈춘다. 층 밖의 점도 보수 밀도가 0이면 멈추지 않고
    // 건너뛰므로, 매질이 층 밖의 밀도를 줄 때는 읽어 보고 정한다.
    Result<void> AddShadowPoints(uint32 index, uint32 light) noexcept {
        if (!input_.lights[light].enabled) {
            return Result<void>::Success();
        }

        const Sample& sample = samples_[index];
        const float step = 1.0f / static_cast<float>(input_.shadowSampleCount);
        float previous = 0.0f;
        for (float shadowT = step; shadowT <= ShadowEnd && !sample.isShadowStopped[light];
             shadowT += step) {
            const float current = shadowT * shadowT;
            const double delta = static_cast<double>(current - previous);
            const double distanceCm = input_.shadowTracingDistanceCm *
                                      (static_cast<double>(previous) + delta * ShadowJitter);
            previous = current;
            const VolumetricCloudMediumPoint point =
                MakePoint(sample.pointKm +
                              input_.lights[light].toLight * (distanceCm * CentimetersToKilometers),
                          distanceCm, 0.0);
            if (!input_.hasConservativeDensity && !IsInLayer(point)) {
                break;
            }

            if (auto added = AddSecondary(point, {index, light, delta}); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 지면 쪽 x² 분포의 점이다(UE :971–1029). 층 안인지는 보지 않는다.
    Result<void> AddGroundPoints(uint32 index) noexcept {
        const Sample& sample = samples_[index];
        const Vec3d normal = (sample.pointKm - input_.layer.centerKm) * (1.0 / sample.radiusKm);
        const double lengthCm =
            math::Min(VolumetricCloudGroundMaxDistanceCm, sample.altitudeInLayerCm);
        double previous = 0.0;
        for (uint32 step = 1; step <= VolumetricCloudGroundSampleCount; ++step) {
            const double t = static_cast<double>(step) / VolumetricCloudGroundSampleCount;
            const double current = t * t;
            const double delta = current - previous;
            const double distanceCm = lengthCm * (current - ShadowJitter * delta);
            previous = current;
            const VolumetricCloudMediumPoint point = MakePoint(
                sample.pointKm - normal * (distanceCm * CentimetersToKilometers), distanceCm, 0.0);
            const double meters = lengthCm * VolumetricCloudCentimetersToMeters * delta;
            if (auto added = AddSecondary(point, {index, RenderAtmosphereLightCount, meters});
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddSecondary(const VolumetricCloudMediumPoint& point,
                              const SecondaryTarget& target) noexcept {
        points_[secondaryCount_] = point;
        targets_[secondaryCount_] = target;
        ++secondaryCount_;
        return secondaryCount_ == BatchCount ? FlushSecondary() : Result<void>::Success();
    }

    Result<void> FlushSecondary() noexcept {
        const uint32 count = secondaryCount_;
        secondaryCount_ = 0;
        if (count == 0) {
            return Result<void>::Success();
        }

        if (auto read = Read(VolumetricCloudMediumUse::Extinction, count); !read) {
            return read;
        }

        for (uint32 index = 0; index < count; ++index) {
            const VolumetricCloudMediumValue& value = values_[index];
            const SecondaryTarget& target = targets_[index];
            Sample& sample = samples_[target.sample];
            if (!(value.conservativeDensity > 0.0)) {
                continue;
            }

            const Vec3d extinction = ClampPositive(value.extinction, VolumetricCloudMaxCoefficient);
            if (target.slot == RenderAtmosphereLightCount) {
                sample.groundDepth += extinction * target.weight;
                continue;
            }

            // 멈춘 뒤에 이미 읽어 둔 점은 버린다.
            bool& isStopped = sample.isShadowStopped[target.slot];
            isStopped = isStopped || !IsInLayer(points_[index]);
            if (!isStopped) {
                sample.shadowDepth[target.slot] += extinction * target.weight;
            }
        }

        return Result<void>::Success();
    }

    // 광원 light의 항마다 투과율(구름 그림자)이다.
    void LightTransmittances(const Sample& sample, uint32 light,
                             const VolumetricCloudOctaves& media,
                             Vec3d (&out)[VolumetricCloudMaxOctaveCount]) const noexcept {
        for (Vec3d& value : out) {
            value = Vec3d(1.0, 1.0, 1.0);
        }

        if (!sample.scatters || !input_.lights[light].enabled) {
            return;
        }

        if (input_.lightTransmittance == VolumetricCloudLightTransmittance::ShadowMap) {
            // GPU처럼 카메라 기준 위치(방향 × 거리 cm)로 읽는 회색 광학 깊이다(44.5d절 VC4b).
            const double opticalDepth = input_.shadowOpticalDepth(
                light, input_.direction * sample.distanceCm, input_.shadowContext);
            for (uint32 octave = 0; octave < media.count; ++octave) {
                const double value = VolumetricCloudShadowMapOctaveTransmittance(
                    opticalDepth, extinctionFactor_, octave);
                out[octave] = Vec3d(value, value, value);
            }
        } else if (input_.lightTransmittance == VolumetricCloudLightTransmittance::RayMarch) {
            // 항의 소멸 배율은 1, f, f³이다(그림자 맵의 1, f, f²와 다르다 — UE와 같다).
            const double shadowMeters =
                input_.shadowTracingDistanceCm * VolumetricCloudCentimetersToMeters;
            double factor = 1.0;
            double next = extinctionFactor_;
            for (uint32 octave = 0; octave < media.count; ++octave) {
                out[octave] = ExpNegative(sample.shadowDepth[light] * factor * shadowMeters);
                factor *= next;
                next *= next;
            }
        }
    }

    // 먼 하늘빛과 지면 기여다.
    Vec3d SkyLuminance(const Sample& sample,
                       const Vec3d (&atmosphere)[RenderAtmosphereLightCount]) const noexcept {
        const double visibility =
            input_.overridesAmbientOcclusion
                ? sample.ambientOcclusion
                : ClampPositive(input_.skyLightBottomVisibility + sample.normAltitude, 1.0);
        Vec3d sky = input_.distantSkyLuminance * visibility;
        if (!sample.hasGround) {
            return sky;
        }

        // 지면 기여(44.5f절 VC6f — UE :967–1036)는 광원 raw 조도의 Lambert 지면 반사다.
        const Vec3d normal = (sample.pointKm - input_.layer.centerKm) * (1.0 / sample.radiusKm);
        const double brdf = ClampPositive(Dot(input_.lights[0].toLight, normal), 1.0) /
                            math::Pi<double> * VolumetricCloudGroundHemisphereIsotropic;
        Vec3d scattered;
        for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
            if (input_.lights[light].enabled) {
                scattered += atmosphere[light] * input_.lights[light].rawIlluminance;
            }
        }

        sky += scattered * input_.groundAlbedo * brdf * ExpNegative(sample.groundDepth);
        return sky;
    }

    // 표본 하나의 휘도를 쌓고 구간을 적는다.
    Result<void> Shade(const Sample& sample) noexcept {
        const uint32 octaveCount = input_.advanced ? input_.octaveCount : 0u;
        VolumetricCloudOctaves media[RenderAtmosphereLightCount];
        Vec3d shadow[RenderAtmosphereLightCount][VolumetricCloudMaxOctaveCount];
        Vec3d atmosphere[RenderAtmosphereLightCount];
        for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
            media[light] = ComputeVolumetricCloudOctaves(
                sample.albedo, sample.extinction, scatteringFactor_, extinctionFactor_,
                phaseFactor_, octaveCount, sample.phases[light]);
            LightTransmittances(sample, light, media[light], shadow[light]);
            atmosphere[light] = Vec3d(1.0, 1.0, 1.0);
        }

        // 대기 광원 0의 불투명 그림자(44.5d절 VC4b2 — UE :1038–1058, 산란 있는 표본만)다.
        if (sample.scatters && input_.opaqueShadow != nullptr) {
            const double opaque = input_.opaqueShadow(input_.direction * sample.distanceCm,
                                                      input_.opaqueShadowContext);
            for (Vec3d& value : shadow[0]) {
                value = value * opaque;
            }
        }

        // 표본마다 대기 투과율(44.5f절 VC6f — UE :922–944)을 켜진 광원의 모든 항에 곱한다.
        for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
            if (input_.atmosphereTransmittance == nullptr || !input_.lights[light].enabled) {
                continue;
            }

            atmosphere[light] =
                input_.atmosphereTransmittance(light, sample.pointKm - input_.layer.centerKm,
                                               input_.atmosphereTransmittanceContext);
            for (Vec3d& value : shadow[light]) {
                value = value * atmosphere[light];
            }
        }

        // 셰이더처럼 높은 항부터 0으로 내려온다.
        const Vec3d sky = SkyLuminance(sample, atmosphere);
        for (uint32 index = media[0].count; index-- > 0;) {
            Vec3d incoming;
            for (uint32 light = 0; light < RenderAtmosphereLightCount; ++light) {
                if (input_.lights[light].enabled) {
                    incoming += shadow[light][index] * input_.lights[light].illuminance *
                                media[light].octaves[index].phase;
                }
            }

            if (index == 0) {
                incoming += sky;
            }

            const VolumetricCloudOctave& octave = media[0].octaves[index];
            const Vec3d scattered = incoming * octave.scattering + sample.emissive;
            const Vec3d safe = SafeExtinction(octave.extinction);
            const Vec3d segment = SegmentTransmittance(octave.extinction);
            column_.luminance +=
                sample.transmittance * Vec3d((scattered.x - scattered.x * segment.x) / safe.x,
                                             (scattered.y - scattered.y * segment.y) / safe.y,
                                             (scattered.z - scattered.z * segment.z) / safe.z);
        }

        if (HasPositive(sample.extinction)) {
            const double weight = math::Min(
                sample.transmittance.x, math::Min(sample.transmittance.y, sample.transmittance.z));
            column_.weightedDistance += sample.distanceCm * weight;
            column_.weights += weight;
        }

        return segments_ == nullptr ? Result<void>::Success() : AppendSegment(sample);
    }

    Result<void> AppendSegment(const Sample& sample) noexcept {
        VolumetricCloudColumnSegment segment;
        segment.distanceCm = static_cast<float>(sample.cellDistanceCm);
        segment.luminance = Vec3(column_.luminance);
        segment.transmittance = Vec3(sample.transmittanceAfter);
        segment.weightedDistance = static_cast<float>(column_.weightedDistance);
        segment.weights = static_cast<float>(column_.weights);
        ++column_.count;
        return segments_->TryPushBack(segment);
    }

    const VolumetricCloudTraceInput& input_;
    VolumetricCloudMedium& medium_;
    Array<VolumetricCloudColumnSegment>* segments_;
    VolumetricCloudColumn column_;
    uint32 tracedCount_ = 0;
    uint32 skipCount_ = 1;
    double stepMeters_ = 0.0;
    double skippingRadiusCm_ = 0.0;
    double cosThetas_[RenderAtmosphereLightCount] = {};
    double rayPhases_[RenderAtmosphereLightCount] = {};
    double scatteringFactor_ = 1.0;
    double extinctionFactor_ = 1.0;
    double phaseFactor_ = 1.0;
    // 걸은 데까지의 투과율과, 멈춤 문턱에 닿았는가다.
    Vec3d transmittance_{1.0, 1.0, 1.0};
    bool isStopped_ = false;
    uint32 sampleCount_ = 0;
    uint32 secondaryCount_ = 0;
    Sample samples_[BatchCount];
    VolumetricCloudMediumPoint points_[BatchCount];
    VolumetricCloudMediumValue values_[BatchCount];
    double partDistances_[BatchCount] = {};
    SecondaryTarget targets_[BatchCount];
};

// 셰이더의 깊이 버퍼 거리(km)다. half 최대에서 자른다.
double DepthBufferKm(const VolumetricCloudTraceInput& input) noexcept {
    return math::Min(input.depthCm * CentimetersToKilometers, VolumetricCloudNoDepthKm);
}

VolumetricCloudTraceRange RangeOf(const VolumetricCloudTraceInput& input) noexcept {
    return ComputeVolumetricCloudTraceRange(input.layer, input.cameraKm, input.direction, true,
                                            DepthBufferKm(input) *
                                                VolumetricCloudKilometersToCentimeters,
                                            input.orthographic, input.orthoFarPlaneCm);
}

bool HasMissingShadowMap(const VolumetricCloudTraceInput& input) noexcept {
    return input.lightTransmittance == VolumetricCloudLightTransmittance::ShadowMap &&
           input.shadowOpticalDepth == nullptr;
}

} // namespace VolumetricCloudTrace_cpp

Result<VolumetricCloudColumn>
TraceVolumetricCloudColumn(const VolumetricCloudTraceInput& input, VolumetricCloudMedium& medium,
                           Array<VolumetricCloudColumnSegment>& segments) noexcept {
    using namespace VolumetricCloudTrace_cpp;
    if (HasMissingShadowMap(input)) {
        return Result<VolumetricCloudColumn>::Failure(ErrorCode::InvalidArgument);
    }

    const VolumetricCloudTraceRange range = RangeOf(input);
    if (!range.trace) {
        VolumetricCloudColumn empty;
        empty.first = segments.Size();
        return Result<VolumetricCloudColumn>::Success(empty);
    }

    const usize first = segments.Size();
    March march(input, medium, range, &segments);
    if (auto traced = march.Run(); !traced) {
        const ErrorCode code = traced.Error();
        (void)segments.TryResize(first);
        return Result<VolumetricCloudColumn>::Failure(code);
    }

    return Result<VolumetricCloudColumn>::Success(march.Column());
}

VolumetricCloudColumnCut CutVolumetricCloudColumn(const VolumetricCloudColumn& column,
                                                  Span<const VolumetricCloudColumnSegment> segments,
                                                  double distanceCm) noexcept {
    using namespace VolumetricCloudTrace_cpp;
    VolumetricCloudColumnCut cut;
    // 거리보다 앞에서 시작하는 구간의 수다. 구간은 표본의 jitter × 간격 앞에서 시작한다.
    const double lead = column.jitter * column.stepCm;
    usize low = 0;
    usize high = column.count;
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const VolumetricCloudColumnSegment& segment = segments[column.first + middle];
        if (static_cast<double>(segment.distanceCm) - lead < distanceCm) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low == 0) {
        cut.aerialDistanceCm = distanceCm;
        return cut;
    }

    const VolumetricCloudColumnSegment& last = segments[column.first + low - 1];
    const double fraction =
        (distanceCm - (static_cast<double>(last.distanceCm) - lead)) / column.stepCm;
    double weightedDistance = column.weightedDistance;
    double weights = column.weights;
    if (fraction >= 1.0 && low == column.count) {
        cut.luminance = column.luminance;
        cut.transmittance = column.transmittance;
    } else if (fraction >= 1.0) {
        cut.luminance = Vec3d(last.luminance);
        cut.transmittance = Vec3d(last.transmittance);
        weightedDistance = static_cast<double>(last.weightedDistance);
        weights = static_cast<double>(last.weights);
    } else {
        VolumetricCloudColumnSegment before;
        before.transmittance = Vec3(1.0f, 1.0f, 1.0f);
        if (low > 1) {
            before = segments[column.first + low - 2];
        }

        // 구간 안의 소멸이 고르면 투과율은 T0·(T1/T0)^f, 휘도는 그 투과율로 적분한 몫이다.
        const auto split = [fraction](float luminance0, float luminance1, float transmittance0,
                                      float transmittance1, double& luminance,
                                      double& transmittance) noexcept {
            const double t0 = static_cast<double>(transmittance0);
            const double ratio =
                t0 > 0.0 ? math::Min(static_cast<double>(transmittance1) / t0, 1.0) : 1.0;
            const double power = platform::PlatformMath::Pow(ratio, fraction);
            const double loss = 1.0 - ratio;
            const double share = loss > MinSegmentLoss ? (1.0 - power) / loss : fraction;
            const double l0 = static_cast<double>(luminance0);
            luminance = l0 + (static_cast<double>(luminance1) - l0) * share;
            transmittance = t0 * power;
        };
        split(before.luminance.x, last.luminance.x, before.transmittance.x, last.transmittance.x,
              cut.luminance.x, cut.transmittance.x);
        split(before.luminance.y, last.luminance.y, before.transmittance.y, last.transmittance.y,
              cut.luminance.y, cut.transmittance.y);
        split(before.luminance.z, last.luminance.z, before.transmittance.z, last.transmittance.z,
              cut.luminance.z, cut.transmittance.z);
        const double weight =
            fraction * (static_cast<double>(last.weights) - static_cast<double>(before.weights));
        weights = static_cast<double>(before.weights) + weight;
        weightedDistance = static_cast<double>(before.weightedDistance) +
                           weight * math::Min(static_cast<double>(last.distanceCm), distanceCm);
    }

    cut.hasMedium = weights > 0.0;
    cut.aerialDistanceCm =
        math::Min(AerialDistance(weightedDistance, weights, column.tMaxCm), distanceCm);
    return cut;
}

Vec3d CoverVolumetricCloud(const Vec3d& luminance, const Vec3d& transmittance,
                           const Vec4d& over) noexcept {
    using namespace VolumetricCloudTrace_cpp;
    return Vec3d(over.x, over.y, over.z) * (1.0 - MeanOf(transmittance)) + luminance * over.w;
}

double VolumetricCloudGrayTransmittance(const Vec3d& transmittance, double stopThreshold) noexcept {
    using namespace VolumetricCloudTrace_cpp;
    const double mean = MeanOf(transmittance);
    return mean < stopThreshold ? 0.0 : mean;
}

VolumetricCloudLayerReferenceResult
EvaluateVolumetricCloudLayerReference(const VolumetricCloudLayerReferenceInput& input) noexcept {
    using namespace VolumetricCloudTrace_cpp;
    const double invalid = platform::PlatformMath::QuietNaN<double>();
    VolumetricCloudLayerReferenceResult rejected;
    rejected.color = Vec4d(invalid, invalid, invalid, invalid);
    if (HasMissingShadowMap(input)) {
        return rejected;
    }

    VolumetricCloudLayerReferenceResult result;
    result.depthKm = Vec2d(VolumetricCloudNoDepthKm, VolumetricCloudNoDepthKm);
    const double depthKm = DepthBufferKm(input);
    // 깊이 버퍼를 읽는 단계에 이르면(층과 만나고 시작 최대 거리 안 — 최대 거리 방식·시작 거리 전)
    // 깊이 출력은 깊이 거리다.
    VolumetricCloudLayer layerNoLimits = input.layer;
    layerNoLimits.tracingMaxDistanceMode =
        RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint;
    layerNoLimits.tracingMaxDistanceCm = NumericLimits<double>::Max();
    layerNoLimits.tracingStartDistanceFromCameraCm = 0.0;
    // 직교 원점이 꼭대기 구 안이면 깊이 버퍼를 읽기 전에 끝난다(44.5f절 VC6e — UE :566).
    const double originRadiusKm = (input.cameraKm - input.layer.centerKm).Length();
    const bool orthoInside = input.orthographic && originRadiusKm < input.layer.topRadiusKm;
    if (!orthoInside &&
        ComputeVolumetricCloudTraceRange(layerNoLimits, input.cameraKm, input.direction, false, 0.0)
            .trace) {
        result.depthKm = Vec2d(depthKm, depthKm);
    }

    const VolumetricCloudTraceRange range = RangeOf(input);
    if (!range.trace) {
        return result;
    }

    ConstantMedium medium(input);
    March march(input, medium, range, nullptr);
    if (auto traced = march.Run(); !traced) {
        return rejected;
    }

    const VolumetricCloudColumn& column = march.Column();
    const double tAp = AerialDistance(column.weightedDistance, column.weights, column.tMaxCm);
    Vec3d luminance = column.luminance;
    // 공중 원근(44.5f절 VC6a — UE :1516–1541)은 tAP 한 점의 값을 구름 휘도 위에 덮는다.
    if (input.aerialPerspective != nullptr && column.weights > 0.0) {
        luminance = CoverVolumetricCloud(
            luminance, column.transmittance,
            input.aerialPerspective(input.direction * tAp, input.aerialPerspectiveContext));
    }

    const double gray = VolumetricCloudGrayTransmittance(column.transmittance,
                                                         input.stopTracingTransmittanceThreshold);
    result.color = Vec4d(luminance.x, luminance.y, luminance.z, gray);
    result.depthKm = Vec2d(
        (gray > NoCloudTransmittance ? column.tMaxCm : tAp) * CentimetersToKilometers, depthKm);
    return result;
}

} // namespace rocks::render
