#include <IgnisCore/Estimate/BakePathEstimator.h>

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeRadianceSum.h>
#include <IgnisCore/Estimate/BakeRayOffset.h>
#include <IgnisCore/Estimate/BakeSampling.h>
#include <IgnisCore/Sky/BakeSkyMedium.h>

namespace rocks::ignis {

namespace BakePathEstimator_cpp {

constexpr float InversePi = static_cast<float>(1.0 / BakePi);
// 반구 균일 분포의 확률 밀도다.
constexpr float HemispherePdf = static_cast<float>(0.5 / BakePi);

float MaxChannel(const Vec3& color) noexcept {
    return math::Max(math::Max(color.x, color.y), color.z);
}

// 확률 밀도 pdf로 뽑은 표본의 MIS 가중이다(power heuristic). 제곱이 넘치지 않게 비로 계산한다.
double PowerHeuristic(double pdf, double otherPdf) noexcept {
    if (pdf < otherPdf) {
        const double ratio = pdf / otherPdf;
        return ratio * ratio / (1.0 + ratio * ratio);
    }

    const double ratio = pdf > 0.0 ? otherPdf / pdf : 0.0;
    return 1.0 / (1.0 + ratio * ratio);
}

bool IsZero(const Vec3& value) noexcept {
    return value.x == 0.0f && value.y == 0.0f && value.z == 0.0f;
}

} // namespace BakePathEstimator_cpp

// 추적 중인 경로의 상태다.
struct BakePathEstimator::Path {
    bool IsFirst() const noexcept {
        return bounce == 0;
    }

    // 빛을 texel이나 표본점의 항에 나눠 담는 정점인지다. 표면에서 시작한 경로에는 없다.
    bool IsReceiver() const noexcept {
        return IsFirst() && !isFromSurface;
    }

    // 볼륨 라이트맵의 표본점인지다. 표면이 아니라 법선이 없다.
    bool IsVolume() const noexcept {
        return IsFirst() && volume != nullptr;
    }

    BakeLightUse Use() const noexcept {
        return IsFirst() ? BakeLightUse::Direct : BakeLightUse::Indirect;
    }

    // direction에서 오는 광원의 빛을 이 정점이 받는지다. 표면 아래에서 오는 빛은 받지 않는다. 첫
    // 정점의 하늘만 예외로, 셰이딩 법선 쪽이면 광선이 가림을 정한다. 볼륨 표본점은 제 반구에서
    // 오는 빛만 받는다.
    bool Accepts(const Vec3& direction, bool isSky) const noexcept {
        if (IsVolume()) {
            return isUp ? direction.z >= 0.0f : direction.z < 0.0f;
        }

        return (IsReceiver() && isSky) || Dot(direction, geometricNormal) > 0.0f;
    }

    // 방향 표본이 direction을 고를 확률 밀도다. cosine은 셰이딩 법선과의 내적이다.
    float DirectionPdf(float cosine) const noexcept {
        return IsVolume() ? BakePathEstimator_cpp::HemispherePdf
                          : cosine * BakePathEstimator_cpp::InversePi;
    }

    // 볼륨 표본점은 기하 법선이 0이라 밀리지 않는다.
    Vec3 RayOrigin() const noexcept {
        return OffsetBakeRayOrigin(position, hitDistance, geometricNormal);
    }

    const BakePathStart* start = nullptr;
    // 눈에 보이는 표면에서 시작했다(EstimateReflected). 첫 정점의 빛도 반사율을 곱해 indirect에
    // 더한다.
    bool isFromSurface = false;
    // 표면에서 시작한 경로의 첫 정점에 닿는 직접광의 투과율이다(아니면 null).
    const BakeSkyMedium* medium = nullptr;
    // 볼륨 표본점에서 시작한 경로의 직접 항과 모음 항이다(아니면 null). 나머지 결과는 out에 있다.
    BakeVolumePathSample* volume = nullptr;
    // 볼륨 표본점이 굽는 반구다.
    bool isUp = false;
    BakePathSample out;
    int32 bounce = 0;

    // 지금 정점이다.
    Vec3 position;
    Vec3 geometricNormal;
    Vec3 shadingNormal;
    Vec3 albedo{1.0f, 1.0f, 1.0f};
    float hitDistance = 0.0f;
    // 지금 정점의 광원 고르기 가중 합이다.
    double totalWeight = 0.0;

    // 이 정점에서 고른 다음 방향과 그 pdf다.
    BakeDirectionSample next;
    // 지금 정점까지의 곱이다(첫 정점의 1 / pdf는 들지 않는다).
    Vec3 throughput{1.0f, 1.0f, 1.0f};

    // 첫 정점에서 고른 방향으로 들어온 간접 휘도다.
    Vec3 firstDirection;
    float firstPdf = 0.0f;
    Vec3 indirect;
};

BakePathSample BakePathEstimator::Estimate(const BakePathStart& start,
                                           BakeSequence sequence) const noexcept {
    using namespace BakePathEstimator_cpp;
    Path path;
    path.start = &start;
    path.position = start.position;
    path.geometricNormal = start.geometricNormal;
    path.shadingNormal = start.shadingNormal;
    Walk(path, sequence);
    if (path.firstPdf > 0.0f) {
        const Vec3 weighted = path.indirect * (1.0f / path.firstPdf);
        path.out.isValid = path.out.isValid && IsBakeRadiance(weighted);
        AddBakeRadiance(path.out.gathered,
                        start.isFlipped ? -path.firstDirection : path.firstDirection,
                        Dot(path.firstDirection, start.shadingNormal), weighted);
    }

    return path.out;
}

BakeReflectedSample BakePathEstimator::EstimateReflected(const BakeSurfacePoint& surface,
                                                         float hitDistance,
                                                         const BakeSkyMedium& medium,
                                                         BakeSequence sequence) const noexcept {
    const BakePathStart start{.position = surface.position,
                              .geometricNormal = surface.geometricNormal,
                              .shadingNormal = surface.shadingNormal,
                              .component = BakeNoComponent};
    Path path;
    path.start = &start;
    path.isFromSurface = true;
    path.medium = &medium;
    path.position = surface.position;
    path.geometricNormal = surface.geometricNormal;
    path.shadingNormal = surface.shadingNormal;
    path.albedo = surface.albedo;
    path.hitDistance = hitDistance;
    Walk(path, sequence);
    return BakeReflectedSample{.radiance = path.indirect,
                               .overflowRays = path.out.overflowRays,
                               .isValid = path.out.isValid && IsBakeRadiance(path.indirect)};
}

BakeVolumePathSample BakePathEstimator::EstimateVolume(const Vec3& position, bool isUp,
                                                       BakeSequence sequence) const noexcept {
    using namespace BakePathEstimator_cpp;
    const BakePathStart start{.position = position,
                              .geometricNormal = Vec3(),
                              .shadingNormal = Vec3(),
                              .component = BakeNoComponent};
    BakeVolumePathSample out;
    Path path;
    path.start = &start;
    path.volume = &out;
    path.isUp = isUp;
    path.position = position;
    Walk(path, sequence);
    out.isValid = path.out.isValid;
    if (path.firstPdf > 0.0f) {
        const Vec3 weighted = path.indirect * (1.0f / path.firstPdf);
        out.isValid = out.isValid && IsBakeRadiance(weighted);
        out.gathered.AddRadiance(path.firstDirection, weighted);
    }

    out.skyVisibility = path.out.skyVisibility;
    out.backface = path.out.backface;
    out.overflowRays = path.out.overflowRays;
    return out;
}

void BakePathEstimator::Walk(Path& path, BakeSequence sequence) const noexcept {
    using namespace BakePathEstimator_cpp;
    const int32 maxBounces = trace_->Scene().settings.maxBounces;
    for (;; ++path.bounce) {
        if (!path.IsFirst() && (!Advance(path) || path.bounce >= maxBounces)) {
            break;
        }

        const BakeSample4 random = sequence.Next4D();
        path.totalWeight = lighting_->TotalWeight(path.position, path.Use());
        AddLightSample(path, random);

        path.next = path.IsVolume()
                        ? SampleBakeUniformHemisphere(random.x, random.y, path.isUp)
                        : SampleBakeCosineHemisphere(random.x, random.y, path.shadingNormal);
        // 반사 정점에서 표면 아래로 가는 방향은 빛을 나르지 않는다. 첫 정점은 광선이 가린다.
        if (!(path.next.pdf > 0.0f) ||
            (!path.IsReceiver() && Dot(path.next.direction, path.geometricNormal) <= 0.0f)) {
            break;
        }

        AddDirectionSample(path);
        if (path.IsReceiver()) {
            path.firstDirection = path.next.direction;
            path.firstPdf = path.next.pdf;
            continue;
        }

        const Vec3 throughput = path.throughput * path.albedo;
        const float current = MaxChannel(path.throughput);
        const float ratio = current > 0.0f ? MaxChannel(throughput) / current : 0.0f;
        const float survival = math::Sqrt(math::Clamp(ratio, 0.0f, 1.0f));
        if (random.w >= survival) {
            break;
        }

        path.throughput = throughput * (1.0f / survival);
    }
}

bool BakePathEstimator::Advance(Path& path) const noexcept {
    using namespace BakePathEstimator_cpp;
    const BakeRay ray{.origin = path.RayOrigin(),
                      .direction = path.next.direction,
                      .maxDistance = trace_->MaxDistance(),
                      .component = path.start->component,
                      .lod = path.start->lod};
    const BakeRayHit hit = query_->TraceClosest(ray);
    path.out.overflowRays += hit.isOverflow ? 1u : 0u;
    path.indirect += path.throughput * hit.emission;
    path.throughput = path.throughput * hit.transmittance;
    if (!hit.IsHit()) {
        return false;
    }

    const BakeSurfacePoint surface = trace_->EvaluateHit(hit, ray.direction);
    if (surface.isInvalidBackface) {
        path.out.backface = path.bounce == 1 ? BakeBackfaceHit::First : BakeBackfaceHit::Later;
        return false;
    }

    path.indirect += path.throughput * surface.emissive;
    path.position = surface.position;
    path.geometricNormal = surface.geometricNormal;
    path.shadingNormal = surface.shadingNormal;
    path.albedo = surface.albedo;
    path.hitDistance = hit.distance;
    return !IsZero(path.throughput);
}

void BakePathEstimator::AddLightSample(Path& path, const BakeSample4& random) const noexcept {
    using namespace BakePathEstimator_cpp;
    const BakeLightUse use = path.Use();
    const BakeLighting::Pick pick =
        lighting_->Choose(path.position, random.x, path.totalWeight, use);
    if (!(pick.probability > 0.0)) {
        return;
    }

    const BakeLightSample sample =
        lighting_->Sample(pick.emitter, path.position, random.y, random.z, use);
    const float cosine = Dot(sample.direction, path.shadingNormal);
    if ((!path.IsVolume() && cosine <= 0.0f) ||
        !path.Accepts(sample.direction, lighting_->IsSky(pick.emitter))) {
        return;
    }

    const double weight =
        sample.isDelta ? 1.0
                       : PowerHeuristic(sample.pdf * pick.probability, path.DirectionPdf(cosine));
    const Vec3 radiance = sample.radianceOverPdf * static_cast<float>(weight / pick.probability);
    const bool isStationarySky =
        path.IsReceiver() && lighting_->IsSky(pick.emitter) && lighting_->HasStationarySky();
    if (path.IsVolume() && isStationarySky && !path.isUp) {
        return;
    }

    const bool isSkyVisibility = isStationarySky && sample.pdf > 0.0f;
    if (IsZero(radiance) && !isSkyVisibility) {
        return;
    }

    const Vec3 visible = TraceLight(path, pick.emitter, sample.direction, sample.distance);
    if (isSkyVisibility && lighting_->CastsShadow(pick.emitter)) {
        const double scale = weight * InversePi / (sample.pdf * pick.probability);
        path.out.skyVisibility += (path.start->isFlipped ? -sample.direction : sample.direction) *
                                  (static_cast<float>(scale) * BakeLuma(visible));
    }

    AddLight(path, pick.emitter, sample.direction, radiance * visible);
}

void BakePathEstimator::AddDirectionSample(Path& path) const noexcept {
    using namespace BakePathEstimator_cpp;
    const BakeLightUse use = path.Use();
    const Vec3 direction = path.next.direction;
    const float inversePdf = 1.0f / path.next.pdf;
    for (uint32 emitter = 0; emitter < lighting_->EmitterCount(); ++emitter) {
        if (!lighting_->IsUsed(emitter, use)) {
            continue;
        }

        const bool isStationarySky =
            path.IsReceiver() && lighting_->IsSky(emitter) && lighting_->HasStationarySky();
        if (path.IsVolume() && isStationarySky && !path.isUp) {
            continue;
        }

        const BakeLightHit hit = lighting_->Evaluate(emitter, path.position, direction, use);
        if (!hit.isHit || !path.Accepts(direction, lighting_->IsSky(emitter))) {
            continue;
        }

        const double lightPdf =
            hit.pdf * lighting_->Probability(emitter, path.position, path.totalWeight, use);
        const double weight = PowerHeuristic(path.next.pdf, lightPdf);
        const Vec3 visible = TraceLight(path, emitter, direction, hit.distance);
        if (isStationarySky && lighting_->CastsShadow(emitter)) {
            path.out.skyVisibility +=
                (path.start->isFlipped ? -direction : direction) *
                (static_cast<float>(weight) * InversePi * inversePdf * BakeLuma(visible));
        }

        AddLight(path, emitter, direction,
                 hit.radiance * visible * (static_cast<float>(weight) * inversePdf));
    }

    const Vec3 environment = lighting_->Environment(direction);
    if (!IsZero(environment)) {
        const uint32 sky = lighting_->EmitterCount();
        const Vec3 visible = TraceLight(path, sky, direction, BakeInfiniteDistance);
        AddLight(path, sky, direction, environment * visible * inversePdf);
    }
}

Vec3 BakePathEstimator::TraceLight(Path& path, uint32 emitter, const Vec3& direction,
                                   float distance) const noexcept {
    // 하늘 광원이 없으면 emitter가 하늘 번호이고 환경색이다. 환경색은 늘 가려진다.
    const bool isEnvironment = emitter == lighting_->EmitterCount();
    if (!isEnvironment && !lighting_->CastsShadow(emitter)) {
        return Vec3(1.0f, 1.0f, 1.0f);
    }

    const BakeRay ray{.origin = path.RayOrigin(),
                      .direction = direction,
                      .maxDistance = math::Min(distance, trace_->MaxDistance()),
                      .component = path.start->component,
                      .lod = path.start->lod};
    const BakeShadow shadow = query_->TraceShadow(
        ray, lighting_->IsSky(emitter) ? BakeRayKind::Indirect : BakeRayKind::DirectShadow);
    path.out.overflowRays += shadow.isOverflow ? 1u : 0u;
    return shadow.transmittance;
}

void BakePathEstimator::AddLight(Path& path, uint32 emitter, const Vec3& direction,
                                 const Vec3& weightedRadiance) const noexcept {
    using namespace BakePathEstimator_cpp;
    path.out.isValid = path.out.isValid && IsBakeRadiance(weightedRadiance);
    const float cosine = Dot(direction, path.shadingNormal);
    if (!path.IsReceiver()) {
        // 하늘과 환경색에는 구름 그림자가 없다.
        const bool isShaded =
            path.medium != nullptr && path.IsFirst() && emitter < lighting_->LightCount();
        const float transmittance =
            isShaded ? path.medium->LightTransmittance(emitter, path.position) : 1.0f;
        path.indirect += path.throughput * path.albedo * weightedRadiance *
                         (math::Max(cosine, 0.0f) * InversePi * transmittance);
        return;
    }

    if (path.IsVolume()) {
        // Stationary 하늘의 직접 항은 런타임이 bent normal로 그린다.
        if (!lighting_->IsSky(emitter)) {
            path.volume->direct.AddRadiance(direction, weightedRadiance);
        } else if (!lighting_->HasStationarySky()) {
            path.volume->gathered.AddRadiance(direction, weightedRadiance);
        }

        return;
    }

    GatheredLightmapSample& sum = !lighting_->IsSky(emitter)      ? path.out.direct
                                  : lighting_->HasStationarySky() ? path.out.stationarySky
                                                                  : path.out.gathered;
    AddBakeRadiance(sum, path.start->isFlipped ? -direction : direction, cosine, weightedRadiance);
}

} // namespace rocks::ignis
