#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <Renderer/VolumetricCloudTrace.h>
#include <TestSupport/Test.h>

#include <math.h>
#include <stdio.h>

// 매질을 점마다 읽는 구름 추적의 시험이다(Docs/Design/Ignis 14.13.2절): 표본을 하나씩 행진하는
// 독립 구현과의 대조, 기둥 자르기, 실패, 이상한 값, 그림자 맵 줄, 광원 입력.
namespace rocks::test {
namespace volumetric_cloud_trace_tests_file {

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

constexpr double TraceKm = 100000.0;
constexpr double InfiniteDistance = platform::PlatformMath::Infinity<double>();

bool TraceNear(double value, double expected, double relative) noexcept {
    return math::Abs(value - expected) <= relative * math::Max(math::Abs(expected), 1.0e-12);
}

bool TraceNear(const Vec3d& value, const Vec3d& expected, double relative) noexcept {
    return TraceNear(value.x, expected.x, relative) && TraceNear(value.y, expected.y, relative) &&
           TraceNear(value.z, expected.z, relative);
}

Vec3d TraceExp(const Vec3d& value) noexcept {
    return Vec3d(platform::PlatformMath::Exp(value.x), platform::PlatformMath::Exp(value.y),
                 platform::PlatformMath::Exp(value.z));
}

// 자리마다 값이 다른 매질이다. 켠 것만 위치에 따라 변한다.
class PatchyCloud final : public render::VolumetricCloudMedium {
public:
    // 보수 밀도가 0인 칸을 둔다.
    bool hasHoles = false;
    // 이 번째 Sample이 실패한다(0이면 실패하지 않는다).
    uint32 failingCall = 0;
    uint32 calls = 0;
    uint32 fullPoints = 0;
    uint32 extinctionPoints = 0;
    bool areBatchesValid = true;
    double scatteringFactor = 0.7;

    static double Wave(double value, double periodCm) noexcept {
        return 0.5 + 0.5 * sin(value / periodCm);
    }

    render::VolumetricCloudMediumValue
    At(const render::VolumetricCloudMediumPoint& point) const noexcept {
        render::VolumetricCloudMediumValue value;
        const double wave = Wave(point.worldCm.x + 2.0 * point.worldCm.z, 41000.0);
        // 층 밖에도 빈칸과 찬 칸이 섞인다.
        if (hasHoles && Wave(point.worldCm.z - point.worldCm.x, 23000.0) < 0.4) {
            value.conservativeDensity = 0.0;
        }

        const double height = 0.2 + point.normAltitude;
        value.extinction = Vec3d(0.0006, 0.0008, 0.0011) * (height * wave);
        value.albedo = Vec3d(0.9, 0.8, 0.7) * (0.5 + 0.5 * wave);
        value.emissive = Vec3d(0.00001, 0.00002, 0.0) * point.normAltitude;
        value.ambientOcclusion = wave;
        value.phaseG = 0.6 * wave;
        value.phaseG2 = -0.3;
        value.phaseBlend = 0.4;
        value.multiScatteringScattering = scatteringFactor;
        value.multiScatteringExtinction = 0.5;
        value.multiScatteringPhase = 0.6;
        // 그림자 거리와 건너뛰기 반지름도 읽는 쪽에 닿는다.
        value.extinction = value.extinction * (1.0 + point.shadowDistanceCm * 1.0e-7);
        value.albedo.x = point.skippingRadiusCm > 0.0 ? value.albedo.x : 0.0;
        return value;
    }

    Result<void> Sample(render::VolumetricCloudMediumUse use,
                        Span<const render::VolumetricCloudMediumPoint> points,
                        Span<render::VolumetricCloudMediumValue> values) noexcept override {
        ++calls;
        if (calls == failingCall) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        areBatchesValid = areBatchesValid && points.Size() == values.Size() && points.Size() > 0 &&
                          points.Size() <= MaxPoints;
        const bool isFull = use != render::VolumetricCloudMediumUse::Extinction;
        (isFull ? fullPoints : extinctionPoints) += static_cast<uint32>(points.Size());
        for (usize index = 0; index < points.Size(); ++index) {
            const render::VolumetricCloudMediumValue value = At(points[index]);
            if (isFull) {
                values[index] = value;
            } else {
                values[index].conservativeDensity = value.conservativeDensity;
                values[index].extinction = value.extinction;
            }
        }

        return Result<void>::Success();
    }
};

// 값 하나를 어디서나 돌려주는 매질이다.
class UniformCloud final : public render::VolumetricCloudMedium {
public:
    render::VolumetricCloudMediumValue value;

    Result<void> Sample(render::VolumetricCloudMediumUse,
                        Span<const render::VolumetricCloudMediumPoint>,
                        Span<render::VolumetricCloudMediumValue> values) noexcept override {
        for (render::VolumetricCloudMediumValue& out : values) {
            out = value;
        }

        return Result<void>::Success();
    }
};

// 카메라 위 높이 [bottomCm, topCm] 사이에만 있는 얇은 구름이다.
class ThinCloud final : public render::VolumetricCloudMedium {
public:
    double bottomCm = 0.0;
    double topCm = 0.0;
    double extinction = 0.0;

    Result<void> Sample(render::VolumetricCloudMediumUse,
                        Span<const render::VolumetricCloudMediumPoint> points,
                        Span<render::VolumetricCloudMediumValue> values) noexcept override {
        for (usize index = 0; index < points.Size(); ++index) {
            const double height = points[index].worldCm.z;
            const double inside = height > bottomCm && height < topCm ? extinction : 0.0;
            values[index].extinction = Vec3d(inside, inside, inside);
        }

        return Result<void>::Success();
    }
};

double TraceShadowDepth(uint32 light, const Vec3d& translatedCm, const void*) noexcept {
    return light == 0 ? 0.4 + 0.3 * PatchyCloud::Wave(translatedCm.x, 50000.0) : 0.1;
}

Vec3d TraceAtmosphere(uint32 light, const Vec3d& planetPositionKm, const void*) noexcept {
    const double value = light == 0 ? 0.8 : 0.6;
    return Vec3d(value, value * 0.9, 0.5 + 0.1 * PatchyCloud::Wave(planetPositionKm.x, 0.4));
}

// 층 1–3 km의 지면에서 비스듬히 올려다보는 광선과 광원 둘이다.
render::VolumetricCloudTraceInput TraceInput() noexcept {
    render::RenderVolumetricCloudDesc cloud;
    cloud.present = true;
    cloud.layerBottomAltitudeKm = 1.0f;
    cloud.layerHeightKm = 2.0f;
    render::VolumetricCloudTraceInput input;
    input.layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    input.cameraKm = Vec3d(0.1, 0.2, 0.0);
    input.direction = Vec3d(0.6, 0.1, 0.5).NormalizedOr(Vec3d());
    input.depthCm = InfiniteDistance;
    input.sampleCountMax = 80.0;
    input.settings.sampleMinCount = 80;
    input.shadowSampleCount = 10.0;
    input.shadowTracingDistanceCm = 2.0 * TraceKm;
    input.stopTracingTransmittanceThreshold = 0.005;
    input.lights[0].toLight = Vec3d(-0.3, 0.2, 0.9).NormalizedOr(Vec3d());
    input.lights[0].illuminance = Vec3d(3.0, 2.5, 2.0);
    input.lights[0].rawIlluminance = Vec3d(3.0, 2.5, 2.0);
    input.lights[0].enabled = true;
    input.lights[1].toLight = Vec3d(0.8, -0.1, 0.3).NormalizedOr(Vec3d());
    input.lights[1].illuminance = Vec3d(0.2, 0.3, 0.6);
    input.lights[1].rawIlluminance = Vec3d(0.1, 0.2, 0.3);
    input.lights[1].enabled = true;
    input.distantSkyLuminance = Vec3d(0.1, 0.2, 0.4);
    input.skyLightBottomVisibility = 0.5;
    input.groundAlbedo = Vec3d(0.4, 0.3, 0.2);
    return input;
}

// 표본을 하나씩 행진하는 구현이다. 추적 셰이더(VolumetricCloudTrace.rsf)의 순서를 그대로 옮겼다.
class SequentialTrace {
public:
    Vec3d luminance;
    Vec3d transmittance{1.0, 1.0, 1.0};
    double weightedDistance = 0.0;
    double weights = 0.0;
    // 매질이 있어 셰이딩한 표본의 수다.
    uint32 shadedCount = 0;

    SequentialTrace(const render::VolumetricCloudTraceInput& input,
                    const PatchyCloud& cloud) noexcept
        : input_(input), cloud_(cloud) {
    }

    void Run() noexcept {
        const render::VolumetricCloudTraceRange range = render::ComputeVolumetricCloudTraceRange(
            input_.layer, input_.cameraKm, input_.direction, true,
            render::VolumetricCloudNoDepthKm * TraceKm);
        const render::VolumetricCloudSampleCounts counts = render::VolumetricCloudSampleCount(
            range.tMaxCm - range.tMinCm, input_.settings, input_.sampleCountMax);
        const double step = (range.tMaxCm - range.tMinCm) / counts.evaluated;
        const double skipping =
            0.865 * render::VolumetricCloudEmptySpaceSkippingSliceDepthCm(input_.settings);
        const uint32 skip = input_.settings.stepSizeOnZeroConservativeDensity;
        ray_ = cloud_.At(PointAt(input_.cameraKm * TraceKm + input_.direction, 0.0, skipping));
        double t = range.tMinCm + input_.jitter * step;
        for (uint32 index = 0; index < counts.traced; ++index) {
            const uint32 parts =
                render::VolumetricCloudNearPartCount(t, step, input_.nearSampleSpacingCm);
            const Cell cell = ReadCell(t, step, parts, skipping);
            double advance = step;
            if (cell.isEmpty) {
                index += skip - 1;
                advance = step * skip;
            } else if (cell.hasMedium) {
                Shade(cell, step * 0.01);
                const double threshold = input_.stopTracingTransmittanceThreshold;
                if (transmittance.x < threshold && transmittance.y < threshold &&
                    transmittance.z < threshold) {
                    return;
                }
            }

            t += advance;
        }
    }

private:
    // 표본 칸 하나에서 읽은 매질을 모은 값이다.
    struct Cell {
        bool isEmpty = true;
        bool hasMedium = false;
        double t = 0.0;
        double normAltitude = 0.0;
        double altitudeInLayerCm = 0.0;
        double phases[2] = {};
        render::VolumetricCloudMediumValue value;
    };

    // 칸을 parts로 나눠 자리마다 읽는다. 소멸과 발광은 parts로 나눈 평균, 나머지는 소멸로 가중한
    // 평균이다(가중한 합을 마지막에 나눈다).
    Cell ReadCell(double t, double step, uint32 parts, double skippingRadiusCm) const noexcept {
        Cell cell;
        cell.value.ambientOcclusion = 0.0;
        double total = 0.0;
        for (uint32 part = 0; part < parts; ++part) {
            const double partT = t + step * ((part + input_.jitter) / parts - input_.jitter);
            const render::VolumetricCloudMediumPoint point = PointAt(
                input_.cameraKm * TraceKm + input_.direction * partT, 0.0, skippingRadiusCm);
            const render::VolumetricCloudMediumValue value = cloud_.At(point);
            if (!(value.conservativeDensity > 0.0)) {
                continue;
            }

            cell.isEmpty = false;
            if (point.normAltitude <= 0.0 || point.normAltitude >= 1.0) {
                continue;
            }

            // 소멸이 모두 0이어도 나눌 수 있게 아주 작은 값을 더한다.
            const double weight =
                math::Max(value.extinction.x, math::Max(value.extinction.y, value.extinction.z)) +
                1.0e-30;
            cell.hasMedium = true;
            total += weight;
            cell.t += partT * weight;
            cell.normAltitude += point.normAltitude * weight;
            cell.altitudeInLayerCm += point.altitudeInLayerCm * weight;
            cell.phases[0] += PhaseOf(value, 0) * weight;
            cell.phases[1] += PhaseOf(value, 1) * weight;
            cell.value.ambientOcclusion += value.ambientOcclusion * weight;
            cell.value.albedo += value.albedo * weight;
            cell.value.extinction += value.extinction * (1.0 / parts);
            cell.value.emissive += value.emissive * (1.0 / parts);
        }

        if (cell.hasMedium) {
            cell.t /= total;
            cell.normAltitude /= total;
            cell.altitudeInLayerCm /= total;
            cell.phases[0] /= total;
            cell.phases[1] /= total;
            cell.value.ambientOcclusion /= total;
            cell.value.albedo = cell.value.albedo * (1.0 / total);
        }

        return cell;
    }

    render::VolumetricCloudMediumPoint PointAt(const Vec3d& worldCm, double shadowDistanceCm,
                                               double skippingRadiusCm) const noexcept {
        const double radiusKm = (worldCm / TraceKm - input_.layer.centerKm).Length();
        render::VolumetricCloudMediumPoint point;
        point.worldCm = worldCm;
        point.shadowDistanceCm = shadowDistanceCm;
        point.skippingRadiusCm = skippingRadiusCm;
        point.altitudeCm = (radiusKm - input_.layer.planetRadiusKm) * TraceKm;
        point.altitudeInLayerCm = (radiusKm - input_.layer.bottomRadiusKm) * TraceKm;
        point.normAltitude =
            math::Clamp((radiusKm - input_.layer.bottomRadiusKm) /
                            (input_.layer.topRadiusKm - input_.layer.bottomRadiusKm),
                        0.0, 1.0);
        return point;
    }

    double PhaseOf(const render::VolumetricCloudMediumValue& value, uint32 light) const noexcept {
        if (!input_.advanced) {
            return 1.0 / (4.0 * math::Pi<double>);
        }

        const render::VolumetricCloudMediumValue& used = input_.perSamplePhase ? value : ray_;
        return render::VolumetricCloudPhase(Dot(input_.lights[light].toLight, input_.direction),
                                            used.phaseG, used.phaseG2, used.phaseBlend);
    }

    Vec3d ShadowDepth(const Vec3d& worldCm, uint32 light) const noexcept {
        Vec3d depth;
        const float step = 1.0f / static_cast<float>(input_.shadowSampleCount);
        float previous = 0.0f;
        for (float shadowT = step; shadowT <= 1.00001f; shadowT += step) {
            const float current = shadowT * shadowT;
            const double delta = static_cast<double>(current - previous);
            const double distanceCm = input_.shadowTracingDistanceCm * (previous + delta * 0.5);
            previous = current;
            const render::VolumetricCloudMediumPoint point =
                PointAt(worldCm + input_.lights[light].toLight * distanceCm, distanceCm, 0.0);
            const render::VolumetricCloudMediumValue value = cloud_.At(point);
            if (value.conservativeDensity > 0.0) {
                if (point.normAltitude <= 0.0 || point.normAltitude >= 1.0) {
                    break;
                }

                depth += value.extinction * (delta * input_.shadowTracingDistanceCm * 0.01);
            }
        }

        return depth;
    }

    Vec3d GroundLuminance(const Vec3d& worldCm, double altitudeCm,
                          const Vec3d (&atmosphere)[2]) const noexcept {
        const Vec3d normal =
            (worldCm / TraceKm - input_.layer.centerKm).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        const double lengthCm = math::Min(500000.0, altitudeCm);
        Vec3d depth;
        double previous = 0.0;
        for (uint32 step = 1; step <= 5; ++step) {
            const double current = (step / 5.0) * (step / 5.0);
            const double delta = current - previous;
            const double distanceCm = lengthCm * (current - 0.5 * delta);
            previous = current;
            const render::VolumetricCloudMediumValue value =
                cloud_.At(PointAt(worldCm - normal * distanceCm, distanceCm, 0.0));
            if (value.conservativeDensity > 0.0) {
                depth += value.extinction * (lengthCm * 0.01 * delta);
            }
        }

        const double cosine = math::Max(Dot(input_.lights[0].toLight, normal), 0.0);
        const Vec3d raw = atmosphere[0] * input_.lights[0].rawIlluminance +
                          atmosphere[1] * input_.lights[1].rawIlluminance;
        return raw * input_.groundAlbedo * (cosine / math::Pi<double> * 0.5) *
               TraceExp(depth * -1.0);
    }

    void Shade(const Cell& cell, double stepMeters) noexcept {
        ++shadedCount;
        const render::VolumetricCloudMediumValue& value = cell.value;
        const double t = cell.t;
        const Vec3d worldCm = input_.cameraKm * TraceKm + input_.direction * t;
        const uint32 octaves = 1 + (input_.advanced ? input_.octaveCount : 0u);
        const double visibility =
            math::Clamp(input_.skyLightBottomVisibility + cell.normAltitude, 0.0, 1.0);
        Vec3d sky = input_.distantSkyLuminance *
                    (input_.overridesAmbientOcclusion ? value.ambientOcclusion : visibility);
        Vec3d atmosphere[2] = {Vec3d(1.0, 1.0, 1.0), Vec3d(1.0, 1.0, 1.0)};
        for (uint32 light = 0; light < 2 && input_.atmosphereTransmittance != nullptr; ++light) {
            atmosphere[light] = input_.atmosphereTransmittance(
                light, worldCm / TraceKm - input_.layer.centerKm, nullptr);
        }

        const double brightest =
            math::Max(transmittance.x, math::Max(transmittance.y, transmittance.z));
        if (input_.groundContribution && brightest > 0.01) {
            sky += GroundLuminance(worldCm, cell.altitudeInLayerCm, atmosphere);
        }

        const double scatteringFactor = input_.clampsMultiScattering
                                            ? math::Min(ray_.multiScatteringScattering, 1.0)
                                            : ray_.multiScatteringScattering;
        const double scatteringFactors[3] = {
            1.0, scatteringFactor, scatteringFactor * scatteringFactor * scatteringFactor};
        const double e = ray_.multiScatteringExtinction;
        const double extinctionFactors[3] = {1.0, e, e * e * e};
        const double mapFactors[3] = {1.0, e, e * e};
        const double p = ray_.multiScatteringPhase;
        const double phaseFactors[3] = {1.0, p, p * p};
        const Vec3d depths[2] = {ShadowDepth(worldCm, 0), ShadowDepth(worldCm, 1)};
        const double isotropic = 1.0 / (4.0 * math::Pi<double>);
        Vec3d added;
        for (uint32 octave = 0; octave < octaves; ++octave) {
            Vec3d incoming = octave == 0 ? sky : Vec3d();
            for (uint32 light = 0; light < 2; ++light) {
                Vec3d shadow(1.0, 1.0, 1.0);
                if (input_.lightTransmittance ==
                    render::VolumetricCloudLightTransmittance::RayMarch) {
                    shadow = TraceExp(depths[light] * -extinctionFactors[octave]);
                } else if (input_.lightTransmittance ==
                           render::VolumetricCloudLightTransmittance::ShadowMap) {
                    const double depth = TraceShadowDepth(light, input_.direction * t, nullptr);
                    shadow = Vec3d(1.0, 1.0, 1.0) *
                             platform::PlatformMath::Exp(-depth * mapFactors[octave]);
                }

                const double phase =
                    isotropic + (cell.phases[light] - isotropic) * phaseFactors[octave];
                incoming += shadow * atmosphere[light] * input_.lights[light].illuminance * phase;
            }

            const Vec3d extinction = value.extinction * extinctionFactors[octave];
            const Vec3d scattered =
                incoming * value.albedo * value.extinction * scatteringFactors[octave] +
                value.emissive;
            const Vec3d safe(math::Max(extinction.x, 1.0e-6), math::Max(extinction.y, 1.0e-6),
                             math::Max(extinction.z, 1.0e-6));
            const Vec3d segment = TraceExp(safe * -stepMeters);
            added += transmittance * scattered * (Vec3d(1.0, 1.0, 1.0) - segment) *
                     Vec3d(1.0 / safe.x, 1.0 / safe.y, 1.0 / safe.z);
        }

        luminance += added;
        const double weight =
            math::Min(transmittance.x, math::Min(transmittance.y, transmittance.z));
        weightedDistance += t * weight;
        weights += weight;
        const Vec3d safe(math::Max(value.extinction.x, 1.0e-6),
                         math::Max(value.extinction.y, 1.0e-6),
                         math::Max(value.extinction.z, 1.0e-6));
        transmittance = transmittance * TraceExp(safe * -stepMeters);
    }

    const render::VolumetricCloudTraceInput& input_;
    const PatchyCloud& cloud_;
    render::VolumetricCloudMediumValue ray_;
};

// 묶음 행진과 순차 행진을 견준다. isEmpty면 광선이 구름을 하나도 만나지 않아야 하고, 아니면 만나야
// 한다.
void CheckAgainstSequential(const char* name, const render::VolumetricCloudTraceInput& input,
                            PatchyCloud& cloud, bool isEmpty = false) noexcept {
    Array<render::VolumetricCloudColumnSegment> segments(TestAllocator());
    const auto traced = render::TraceVolumetricCloudColumn(input, cloud, segments);
    REQUIRE(traced.IsOk());
    const render::VolumetricCloudColumn& column = traced.Value();
    SequentialTrace expected(input, cloud);
    expected.Run();
    printf("  %s: luminance %.6f %.6f, transmittance %.6f %.6f, %u segments, %u + %u points\n",
           name, column.luminance.x, expected.luminance.x, column.transmittance.y,
           expected.transmittance.y, column.count, cloud.fullPoints, cloud.extinctionPoints);
    CHECK(cloud.areBatchesValid);
    CHECK(column.isTraced && column.count == segments.Size());
    CHECK(column.count == expected.shadedCount && (column.count == 0) == isEmpty);
    CHECK(TraceNear(column.luminance, expected.luminance, 1.0e-9));
    CHECK(TraceNear(column.transmittance, expected.transmittance, 1.0e-9));
    CHECK(TraceNear(column.weightedDistance, expected.weightedDistance, 1.0e-9));
    CHECK(TraceNear(column.weights, expected.weights, 1.0e-9));
}

} // namespace volumetric_cloud_trace_tests_file

using namespace volumetric_cloud_trace_tests_file;

// 갈래마다 표본을 하나씩 행진한 값과 같다.
TEST(Renderer_VolumetricCloudTraceMatchesSequential) {
    {
        PatchyCloud cloud;
        CheckAgainstSequential("plain", TraceInput(), cloud);
    }

    render::VolumetricCloudTraceInput input = TraceInput();
    input.advanced = true;
    input.octaveCount = 2;
    {
        PatchyCloud cloud;
        CheckAgainstSequential("octaves", input, cloud);
    }

    {
        PatchyCloud cloud;
        cloud.scatteringFactor = 1.6;
        CheckAgainstSequential("wide factor", input, cloud);
        PatchyCloud clamped;
        clamped.scatteringFactor = 1.6;
        input.clampsMultiScattering = true;
        CheckAgainstSequential("clamped factor", input, clamped);
        input.clampsMultiScattering = false;
    }

    input.perSamplePhase = true;
    input.overridesAmbientOcclusion = true;
    input.groundContribution = true;
    input.atmosphereTransmittance = &TraceAtmosphere;
    {
        PatchyCloud cloud;
        CheckAgainstSequential("ground", input, cloud);
    }

    // 표본이 여러 묶음이고 그림자 표본이 많다.
    input.sampleCountMax = 300.0;
    input.settings.sampleMinCount = 300;
    input.shadowSampleCount = 24.0;
    {
        PatchyCloud cloud;
        CheckAgainstSequential("many samples", input, cloud);
    }

    input.hasConservativeDensity = true;
    // 마지막 걸음은 묶음보다 넓다. 광선 끝의 찬 칸(표본 282–299)에 4걸음으로 닿는다.
    for (const uint32 skip : {1u, 3u, 72u}) {
        PatchyCloud cloud;
        cloud.hasHoles = true;
        input.settings.stepSizeOnZeroConservativeDensity = skip;
        CheckAgainstSequential("holes", input, cloud);
    }

    input.settings.stepSizeOnZeroConservativeDensity = 1;
    input.lightTransmittance = render::VolumetricCloudLightTransmittance::ShadowMap;
    input.shadowOpticalDepth = &TraceShadowDepth;
    {
        PatchyCloud cloud;
        cloud.hasHoles = true;
        CheckAgainstSequential("shadow map", input, cloud);
    }

    input.lightTransmittance = render::VolumetricCloudLightTransmittance::None;
    {
        PatchyCloud cloud;
        CheckAgainstSequential("no shadow", input, cloud);
    }
}

// 가까운 칸을 나눠 읽어도(44.5g절 VC8c 21) 칸을 하나씩 모은 값과 같다. 표본 20개는 칸이 길어
// 자리가 상한까지 늘고, 80개는 거리에 따라 넷에서 둘로 준다.
TEST(Renderer_VolumetricCloudTraceNearPartsMatchSequential) {
    render::VolumetricCloudTraceInput input = TraceInput();
    input.nearSampleSpacingCm = 800.0;
    input.jitter = 0.3;
    input.advanced = true;
    input.octaveCount = 2;
    input.perSamplePhase = true;
    input.groundContribution = true;
    input.atmosphereTransmittance = &TraceAtmosphere;
    const uint32 sampleCounts[] = {20, 80};
    const uint32 skips[] = {1, 3, 15};
    for (const uint32 sampleCount : sampleCounts) {
        input.sampleCountMax = sampleCount;
        input.settings.sampleMinCount = sampleCount;
        for (const uint32 skip : skips) {
            for (uint32 option = 0; option < 2; ++option) {
                PatchyCloud cloud;
                cloud.hasHoles = option == 1;
                input.hasConservativeDensity = option == 1;
                input.overridesAmbientOcclusion = option == 1;
                input.settings.stepSizeOnZeroConservativeDensity = skip;
                // 표본 20개에서 15개씩 건너뛰면 읽는 칸이 모두 빈칸에 떨어진다.
                CheckAgainstSequential("near parts", input, cloud,
                                       sampleCount == 20 && skip == 15 && option == 1);
            }
        }
    }
}

// 칸에서 읽는 자리의 수다. 간격이 0이면 하나, 가까우면 간격만큼, 멀면 거리에 비례해 준다.
TEST(Renderer_VolumetricCloudNearPartCount) {
    CHECK(render::VolumetricCloudNearPartCount(50000.0, 7500.0, 0.0) == 1);
    CHECK(render::VolumetricCloudNearPartCount(50000.0, 7500.0, 800.0) == 8);
    CHECK(render::VolumetricCloudNearPartCount(50000.0, 3100.0, 800.0) == 4);
    CHECK(render::VolumetricCloudNearPartCount(50000.0, 700.0, 800.0) == 1);
    // 3 km에서는 간격이 24 m, 10 km에서는 80 m다.
    CHECK(render::VolumetricCloudNearPartCount(300000.0, 7500.0, 800.0) == 4);
    CHECK(render::VolumetricCloudNearPartCount(1000000.0, 7500.0, 800.0) == 1);
    render::VolumetricCloudSettings settings;
    CHECK(render::VolumetricCloudNearSampleSpacingCm(settings, false) == 400.0);
    CHECK(render::VolumetricCloudNearSampleSpacingCm(settings, true) == 0.0);
}

// 간격 75 m의 표본 사이에 두께 60 m의 구름이 있다. 한 자리만 읽으면 픽셀마다 다른 jitter가 구름을
// 맞히거나 놓쳐 투과율이 크게 갈린다(화면의 점). 나눠 읽으면 어느 jitter나 비슷하다.
TEST(Renderer_VolumetricCloudTraceNearPartsRemoveDots) {
    render::VolumetricCloudTraceInput input = TraceInput();
    input.cameraKm = Vec3d(0.0, 0.0, 1.5);
    input.direction = Vec3d(0.0, 0.0, 1.0);
    input.sampleCountMax = 20.0;
    input.settings.sampleMinCount = 20;
    ThinCloud cloud;
    cloud.bottomCm = 1.5 * TraceKm + 50000.0;
    cloud.topCm = cloud.bottomCm + 6000.0;
    cloud.extinction = 0.03;
    const double spacings[] = {0.0, 800.0};
    double deviations[2] = {};
    double means[2] = {};
    constexpr uint32 JitterCount = 64;
    for (uint32 option = 0; option < 2; ++option) {
        input.nearSampleSpacingCm = spacings[option];
        double sum = 0.0;
        double squares = 0.0;
        for (uint32 index = 0; index < JitterCount; ++index) {
            input.jitter = (index + 0.5) / JitterCount;
            Array<render::VolumetricCloudColumnSegment> segments(TestAllocator());
            const auto traced = render::TraceVolumetricCloudColumn(input, cloud, segments);
            REQUIRE(traced.IsOk());
            CHECK(TraceNear(traced.Value().stepCm, 7500.0, 1.0e-3));
            const double transmittance = traced.Value().transmittance.x;
            sum += transmittance;
            squares += transmittance * transmittance;
        }

        means[option] = sum / JitterCount;
        deviations[option] = platform::PlatformMath::Sqrt(
            math::Max(squares / JitterCount - means[option] * means[option], 0.0));
    }

    printf("  thin cloud: one point %.4f +- %.4f, parts %.4f +- %.4f\n", means[0], deviations[0],
           means[1], deviations[1]);
    CHECK(deviations[0] > 0.3);
    CHECK(deviations[1] < 0.03);
    CHECK(TraceNear(means[1], platform::PlatformMath::Exp(-0.03 * 60.0), 0.05));
}

// 상수 매질의 참조와 같은 값이고, 기둥의 끝에 공중 원근을 덮으면 참조의 색이다.
TEST(Renderer_VolumetricCloudTraceMatchesReference) {
    render::VolumetricCloudLayerReferenceInput input;
    static_cast<render::VolumetricCloudTraceInput&>(input) = TraceInput();
    input.extinction = Vec3d(0.0004, 0.0005, 0.0006);
    input.albedo = Vec3d(0.9, 0.8, 0.7);
    input.emissive = Vec3d(0.00001, 0.0, 0.0);
    input.aerialPerspective = [](const Vec3d&, const void*) noexcept {
        return Vec4d(0.1, 0.2, 0.3, 0.6);
    };
    UniformCloud cloud;
    cloud.value.extinction = input.extinction;
    cloud.value.albedo = input.albedo;
    cloud.value.emissive = input.emissive;
    Array<render::VolumetricCloudColumnSegment> segments(TestAllocator());
    const auto column = render::TraceVolumetricCloudColumn(input, cloud, segments);
    REQUIRE(column.IsOk());
    const render::VolumetricCloudColumnCut end =
        render::CutVolumetricCloudColumn(column.Value(), segments.View(), InfiniteDistance);
    CHECK(end.hasMedium);
    CHECK(end.luminance == column.Value().luminance);
    CHECK(end.transmittance == column.Value().transmittance);
    const Vec3d covered =
        render::CoverVolumetricCloud(end.luminance, end.transmittance, Vec4d(0.1, 0.2, 0.3, 0.6));
    const double gray = render::VolumetricCloudGrayTransmittance(
        end.transmittance, input.stopTracingTransmittanceThreshold);
    const render::VolumetricCloudLayerReferenceResult reference =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK((covered == Vec3d(reference.color.x, reference.color.y, reference.color.z)));
    CHECK(gray == reference.color.w && gray > 0.0);
    CHECK(render::VolumetricCloudGrayTransmittance(Vec3d(0.004, 0.004, 0.004), 0.005) == 0.0);
}

// 고른 소멸과 발광만 있는 기둥을 자르면 해석 해 T = exp(−σs), L = e/σ·(1 − T)다. 구름이 시작하기
// 전은 비어 있고, tAP는 자른 거리보다 멀지 않으며 거리에 단조다.
TEST(Renderer_VolumetricCloudColumnCut) {
    const render::VolumetricCloudTraceInput input = TraceInput();
    UniformCloud cloud;
    cloud.value.extinction = Vec3d(0.0004, 0.0008, 0.0);
    cloud.value.emissive = Vec3d(0.001, 0.002, 0.003);
    Array<render::VolumetricCloudColumnSegment> segments(TestAllocator());
    // 다른 광선의 구간 뒤에 덧붙어도 된다.
    REQUIRE(render::TraceVolumetricCloudColumn(input, cloud, segments).IsOk());
    const auto traced = render::TraceVolumetricCloudColumn(input, cloud, segments);
    REQUIRE(traced.IsOk());
    const render::VolumetricCloudColumn& column = traced.Value();
    REQUIRE(column.first == segments.Size() / 2 && column.count == 80);

    const render::VolumetricCloudColumnCut before =
        render::CutVolumetricCloudColumn(column, segments.View(), column.tMinCm * 0.5);
    CHECK(!before.hasMedium && before.luminance == Vec3d());
    CHECK((before.transmittance == Vec3d(1.0, 1.0, 1.0)));

    double lastAerial = 0.0;
    for (uint32 index = 1; index < 200; ++index) {
        const double meters = (column.tMaxCm - column.tMinCm) * index / 200.0 * 0.01;
        const double distanceCm = column.tMinCm + meters * 100.0;
        const render::VolumetricCloudColumnCut cut =
            render::CutVolumetricCloudColumn(column, segments.View(), distanceCm);
        const double red = platform::PlatformMath::Exp(-0.0004 * meters);
        const double green = platform::PlatformMath::Exp(-0.0008 * meters);
        CHECK(TraceNear(cut.transmittance.x, red, 1.0e-5));
        CHECK(TraceNear(cut.transmittance.y, green, 1.0e-5));
        CHECK(TraceNear(cut.luminance.x, 0.001 / 0.0004 * (1.0 - red), 1.0e-4));
        CHECK(TraceNear(cut.luminance.y, 0.002 / 0.0008 * (1.0 - green), 1.0e-4));
        // 소멸이 없는 성분은 안전 소멸 1e-6으로 거리에 비례한다.
        CHECK(TraceNear(cut.luminance.z, 0.003 * meters, 1.0e-2));
        CHECK(cut.hasMedium && cut.aerialDistanceCm <= distanceCm);
        CHECK(cut.aerialDistanceCm >= lastAerial);
        lastAerial = cut.aerialDistanceCm;
    }

    const render::VolumetricCloudColumnCut end =
        render::CutVolumetricCloudColumn(column, segments.View(), InfiniteDistance);
    CHECK(end.luminance == column.luminance && end.transmittance == column.transmittance);
    CHECK(TraceNear(end.aerialDistanceCm, column.weightedDistance / column.weights, 1.0e-12));

    // 층과 만나지 않는 광선은 빈 기둥이다.
    render::VolumetricCloudTraceInput down = input;
    down.direction = Vec3d(0.0, 0.0, -1.0);
    const usize size = segments.Size();
    const auto empty = render::TraceVolumetricCloudColumn(down, cloud, segments);
    REQUIRE(empty.IsOk());
    CHECK(!empty.Value().isTraced && empty.Value().count == 0 && segments.Size() == size);
    const render::VolumetricCloudColumnCut none =
        render::CutVolumetricCloudColumn(empty.Value(), segments.View(), InfiniteDistance);
    CHECK(!none.hasMedium && (none.transmittance == Vec3d(1.0, 1.0, 1.0)));
}

// 매질의 실패는 그대로 나오고 덧붙이던 구간을 되돌린다. 그림자 맵 콜백이 없으면 잘못된 인자다.
TEST(Renderer_VolumetricCloudTraceFailure) {
    render::VolumetricCloudTraceInput input = TraceInput();
    input.sampleCountMax = 200.0;
    input.settings.sampleMinCount = 200;
    Array<render::VolumetricCloudColumnSegment> segments(TestAllocator());
    PatchyCloud whole;
    REQUIRE(render::TraceVolumetricCloudColumn(input, whole, segments).IsOk());
    const usize size = segments.Size();
    for (const uint32 call : {1u, 2u, whole.calls}) {
        PatchyCloud cloud;
        cloud.failingCall = call;
        const auto failed = render::TraceVolumetricCloudColumn(input, cloud, segments);
        CHECK(!failed && failed.Error() == ErrorCode::DependencyFailed);
        CHECK(cloud.calls == call && segments.Size() == size);
    }

    input.lightTransmittance = render::VolumetricCloudLightTransmittance::ShadowMap;
    PatchyCloud cloud;
    const auto missing = render::TraceVolumetricCloudColumn(input, cloud, segments);
    CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument && cloud.calls == 0);
}

// NaN과 음수는 0, 너무 큰 값은 위 끝으로 읽는다(HLSL clamp·saturate와 같다).
TEST(Renderer_VolumetricCloudTraceClampsValues) {
    const double invalid = platform::PlatformMath::QuietNaN<double>();
    const render::VolumetricCloudTraceInput input = TraceInput();
    UniformCloud strange;
    strange.value.extinction = Vec3d(invalid, -1.0, 0.0005);
    strange.value.albedo = Vec3d(0.5, invalid, 4.0);
    strange.value.emissive = Vec3d(-3.0, 0.001, invalid);
    UniformCloud clean;
    clean.value.extinction = Vec3d(0.0, 0.0, 0.0005);
    clean.value.albedo = Vec3d(0.5, 0.0, 1.0);
    clean.value.emissive = Vec3d(0.0, 0.001, 0.0);
    Array<render::VolumetricCloudColumnSegment> segments(TestAllocator());
    const auto left = render::TraceVolumetricCloudColumn(input, strange, segments);
    const auto right = render::TraceVolumetricCloudColumn(input, clean, segments);
    REQUIRE((left.IsOk() && right.IsOk()));
    CHECK(left.Value().luminance == right.Value().luminance);
    CHECK(left.Value().transmittance == right.Value().transmittance);
    CHECK(left.Value().luminance.z > 0.0);

    // 불투명한 구름은 첫 표본에서 멈춘다.
    UniformCloud solid;
    solid.value.extinction = Vec3d(1.0e30, 1.0e30, 1.0e30);
    const auto stopped = render::TraceVolumetricCloudColumn(input, solid, segments);
    REQUIRE(stopped.IsOk());
    CHECK(stopped.Value().count == 1 && stopped.Value().transmittance == Vec3d());
}

// 맵의 가로줄은 texel마다 따로 만든 값과 같다. 밀도가 0인 점은 소멸이 없는 점이다.
TEST(Renderer_VolumetricCloudShadowRow) {
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.4, 0.2, 0.7).NormalizedOr(Vec3d());
    sun.atmosphereSunLightIndex = 0;
    sun.castCloudShadows = true;
    const render::VolumetricCloudLayer layer = TraceInput().layer;
    render::VolumetricCloudShadowMap map = render::VolumetricCloudShadowMapOf(
        layer, sun, render::VolumetricCloudSettings(), Vec3d(), 0);
    // 콜백은 그림자 거리를 모르므로 거리에 따른 항이 없는 매질로 견준다.
    class RowCloud final : public render::VolumetricCloudMedium {
    public:
        Result<void> Sample(render::VolumetricCloudMediumUse use,
                            Span<const render::VolumetricCloudMediumPoint> points,
                            Span<render::VolumetricCloudMediumValue> values) noexcept override {
            isExtinctionOnly =
                isExtinctionOnly && use == render::VolumetricCloudMediumUse::Extinction;
            for (usize index = 0; index < points.Size(); ++index) {
                isInOrder = isInOrder && points[index].shadowDistanceCm >= 0.0 &&
                            points[index].skippingRadiusCm == 0.0;
                values[index].extinction = Extinction(points[index].worldCm);
                values[index].conservativeDensity = Density(points[index].worldCm);
            }

            return Result<void>::Success();
        }

        static Vec3d Extinction(const Vec3d& worldCm) noexcept {
            return Vec3d(0.001, 0.002, 0.0) * PatchyCloud::Wave(worldCm.x, 70000.0);
        }

        static double Density(const Vec3d& worldCm) noexcept {
            return PatchyCloud::Wave(worldCm.z, 31000.0) < 0.3 ? 0.0 : 1.0;
        }

        bool isExtinctionOnly = true;
        bool isInOrder = true;
    };
    const auto gray = [](const Vec3d& worldCm, const void*) noexcept {
        const Vec3d extinction = RowCloud::Extinction(worldCm);
        return RowCloud::Density(worldCm) > 0.0 ? (extinction.x + extinction.y + extinction.z) / 3.0
                                                : 0.0;
    };
    RowCloud cloud;
    constexpr usize Width = 97;
    render::VolumetricCloudShadowTexel row[Width];
    bool hasMedium = false;
    for (const double sampleCount : {map.sampleCount, 0.0, 1.0}) {
        map.sampleCount = sampleCount;
        for (const int32 y : {0, 255, 511}) {
            REQUIRE(render::TraceVolumetricCloudShadowRow(
                        layer, map, y, cloud, Span<render::VolumetricCloudShadowTexel>(row, Width))
                        .IsOk());
            for (usize x = 0; x < Width; ++x) {
                const render::VolumetricCloudShadowTexel expected =
                    render::EvaluateVolumetricCloudShadowTexel(
                        layer, map, IntVec2(static_cast<int32>(x), y), gray, nullptr);
                CHECK(row[x].frontDepthKm == expected.frontDepthKm);
                CHECK(TraceNear(row[x].meanExtinction, expected.meanExtinction, 1.0e-12));
                CHECK(TraceNear(row[x].maxOpticalDepth, expected.maxOpticalDepth, 1.0e-12));
                hasMedium = hasMedium || expected.maxOpticalDepth > 0.0;
            }
        }
    }

    CHECK(hasMedium && cloud.isExtinctionOnly && cloud.isInOrder);
}

// 광원 입력(44.5b절 VC2·44.5f절 VC6f): 구름 조도는 raw × 산란 배율이고 광원 표본을 끄면 0이다.
TEST(Renderer_VolumetricCloudLightInput) {
    render::RenderLightDesc light;
    light.direction = Vec3d(0.0, 0.6, 0.8);
    light.cloudScatteredLuminanceScale = Vec3d(2.0, 1.0, 0.5);
    render::VolumetricCloudSettings settings;
    const Vec3d raw(1.0, 2.0, 4.0);
    const render::VolumetricCloudLight on = render::MakeVolumetricCloudLight(light, raw, settings);
    CHECK(on.enabled && on.toLight == light.direction && on.rawIlluminance == raw);
    CHECK((on.illuminance == Vec3d(2.0, 2.0, 2.0)));
    settings.atmosphericLightsSampling = false;
    const render::VolumetricCloudLight off = render::MakeVolumetricCloudLight(light, raw, settings);
    CHECK(off.enabled && off.illuminance == Vec3d() && off.rawIlluminance == raw);

    render::RenderVolumetricCloudDesc cloud;
    render::RenderSkyAtmosphereDesc atmosphere;
    cloud.usePerSampleAtmosphericLightTransmittance = true;
    CHECK(!render::VolumetricCloudUsesPerSampleAtmosphere(cloud, atmosphere));
    atmosphere.present = true;
    CHECK(render::VolumetricCloudUsesPerSampleAtmosphere(cloud, atmosphere));
    cloud.usePerSampleAtmosphericLightTransmittance = false;
    CHECK(!render::VolumetricCloudUsesPerSampleAtmosphere(cloud, atmosphere));
}

} // namespace rocks::test
