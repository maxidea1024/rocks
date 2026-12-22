#include "CpuRayScene.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeClosestCollector.h>
#include <IgnisCore/Estimate/BakeOccluderCollector.h>
#include <IgnisCore/Estimate/BakeShadowCollector.h>
#include <IgnisCore/Estimate/BakeVisibleCollector.h>
#include <IgnisCore/Estimate/DeterministicBody.h>

#include "CpuRaySceneBuilder.h"

namespace rocks::ignis {

namespace CpuRayScene_cpp {

// filter가 받는 질의 문맥이다. Embree가 context 포인터를 그대로 돌려준다.
struct NearestContext : RTCRayQueryContext {
    const BakeTraceScene* trace = nullptr;
    const BakeRay* ray = nullptr;
    double largestTranslation = 0.0;
};

template <class Collector>
struct CollectorContext : NearestContext {
    Collector* collector = nullptr;
};

struct ShadowContext : RTCRayQueryContext {
    BakeShadowCollector* collector = nullptr;
};

double LargestComponent(const Vec3& value) noexcept {
    return math::Max(math::Max(math::Abs(value.x), math::Abs(value.y)), math::Abs(value.z));
}

// 표면의 거리에 둘 여유다. Embree는 상자가 광선 구간 밖이면 건너뛴다. 상자의 거리는 world나 다른
// 인스턴스 공간에서 계산해 표면의 거리와 몇 ulp 다르다. 그래서 표면의 거리에서 바로 자르면 같은
// 자리에 놓인 다른 인스턴스의 면을 놓치고, 어느 쪽을 찾는지가 순회 순서에 달린다. 광선이 면을
// 스칠수록 위치 오차가 거리 오차로 커지므로 cos로 나눈다. 스치는 정도를 모르면(cos이 0) 무한이다.
double SearchSlack(const NearestContext& context, const BakeRayCandidate& hit) noexcept {
    constexpr double RoundingUlps = 16.0;
    constexpr double Epsilon = 1.0 / 8388608.0;
    const Vec3d front = context.trace->FrontOf(hit.instance, hit.triangle);
    const double cosine = math::Abs(Dot(front, Vec3d(context.ray->direction))) / front.Length();
    if (!(cosine > 0.0)) {
        return NumericLimits<double>::Max();
    }

    const double scale =
        hit.distance + LargestComponent(context.ray->origin) + context.largestTranslation;
    return RoundingUlps * Epsilon * scale / cosine;
}

// 막는 표면을 받은 뒤 찾기를 계속할 거리다.
float SearchLimit(const NearestContext& context, const BakeRayCandidate& hit) noexcept {
    const double limit = hit.distance + SearchSlack(context, hit);
    return static_cast<float>(math::Min(limit, static_cast<double>(context.ray->maxDistance)));
}

BakeRayCandidate CandidateOf(const RTCFilterFunctionNArguments& arguments) noexcept {
    // 광선을 하나씩 쏘므로 N은 늘 1이다. Embree는 filter를 부르기 전에 tfar를 후보의 거리로 바꾼다.
    constexpr uint32 Lane = 0;
    constexpr uint32 Level = 0;
    BakeRayCandidate out;
    out.distance = RTCRayN_tfar(arguments.ray, arguments.N, Lane);
    out.instance = RTCHitN_instID(arguments.hit, arguments.N, Lane, Level);
    out.triangle = RTCHitN_primID(arguments.hit, arguments.N, Lane);
    out.weightB = RTCHitN_u(arguments.hit, arguments.N, Lane);
    out.weightC = RTCHitN_v(arguments.hit, arguments.N, Lane);
    return out;
}

// 받은 후보의 자리에서 광선 끝을 줄인다. 더 먼 후보는 모은 쪽이 거른다.
template <class Collector>
void FilterNearest(const RTCFilterFunctionNArguments* arguments) noexcept {
    const auto& context = *static_cast<const CollectorContext<Collector>*>(arguments->context);
    const BakeRayCandidate candidate = CandidateOf(*arguments);
    if (!context.collector->Add(candidate)) {
        arguments->valid[0] = 0;
        return;
    }

    RTCRayN_tfar(arguments->ray, arguments->N, 0) = SearchLimit(context, candidate);
}

// 빛이 더 남지 않은 때만 hit으로 받아 순회를 끝낸다.
void FilterShadow(const RTCFilterFunctionNArguments* arguments) noexcept {
    const auto& context = *static_cast<const ShadowContext*>(arguments->context);
    if (!context.collector->Add(CandidateOf(*arguments))) {
        arguments->valid[0] = 0;
    }
}

RTCRay MakeRay(const BakeRay& ray, float start = 0.0f) noexcept {
    constexpr uint32 AllGeometry = NumericLimits<uint32>::Max();
    RTCRay out{};
    out.org_x = ray.origin.x;
    out.org_y = ray.origin.y;
    out.org_z = ray.origin.z;
    out.dir_x = ray.direction.x;
    out.dir_y = ray.direction.y;
    out.dir_z = ray.direction.z;
    out.tnear = start;
    out.tfar = ray.maxDistance;
    out.mask = AllGeometry;
    return out;
}

} // namespace CpuRayScene_cpp

Result<CpuRayScene> CpuRayScene::TryMake(const BakeTraceScene& trace,
                                         const CpuBackendOptions& options,
                                         const CancelToken& cancel, Allocator& allocator) noexcept {
    CpuRaySceneBuilder builder(trace.Scene(), options, cancel, allocator);
    ErrorCode error = ErrorCode::None;
    RunDeterministicBody([&]() noexcept { error = builder.Build(); });
    if (error != ErrorCode::None) {
        return Result<CpuRayScene>::Failure(error);
    }

    RTCScene const scene = builder.DetachScene();
    return Result<CpuRayScene>::Success(CpuRayScene(trace, builder.DetachDevice(), scene));
}

CpuRayScene::CpuRayScene(const BakeTraceScene& trace, RTCDeviceTy* device,
                         RTCSceneTy* scene) noexcept
    : trace_(&trace), device_(device), scene_(scene) {
    using namespace CpuRayScene_cpp;
    for (const BakeInstance& instance : trace.Scene().instances) {
        largestTranslation_ =
            math::Max(largestTranslation_, LargestComponent(instance.localToWorld.translation));
    }
}

CpuRayScene::CpuRayScene(CpuRayScene&& other) noexcept
    : trace_(other.trace_), largestTranslation_(other.largestTranslation_), device_(other.device_),
      scene_(other.scene_) {
    other.device_ = nullptr;
    other.scene_ = nullptr;
}

CpuRayScene::~CpuRayScene() {
    if (scene_ != nullptr) {
        rtcReleaseScene(scene_);
    }

    if (device_ != nullptr) {
        rtcReleaseDevice(device_);
    }
}

template <class Collector>
void CpuRayScene::FindNearest(const BakeRay& ray, Collector& collector,
                              float start) const noexcept {
    using namespace CpuRayScene_cpp;
    CollectorContext<Collector> context;
    rtcInitRayQueryContext(&context);
    context.collector = &collector;
    context.trace = trace_;
    context.ray = &ray;
    context.largestTranslation = largestTranslation_;
    RTCIntersectArguments arguments;
    rtcInitIntersectArguments(&arguments);
    arguments.context = &context;
    arguments.filter = &FilterNearest<Collector>;
    RTCRayHit query{};
    query.ray = MakeRay(ray, start);
    query.hit.geomID = RTC_INVALID_GEOMETRY_ID;
    query.hit.instID[0] = RTC_INVALID_GEOMETRY_ID;
    rtcIntersect1(scene_, &query, &arguments);
}

BakeRayHit CpuRayScene::TraceClosest(const BakeRay& ray) const noexcept {
    BakeClosestCollector collector(*trace_, ray);
    FindNearest(ray, collector);
    return collector.Finish();
}

float CpuRayScene::TraceOccluder(const BakeRay& ray) const noexcept {
    BakeOccluderCollector collector(*trace_, ray);
    FindNearest(ray, collector);
    return collector.Finish();
}

BakeRayHit CpuRayScene::TraceVisible(const BakeRay& ray,
                                     const BakeRayCandidate* after) const noexcept {
    using namespace CpuRayScene_cpp;
    // 앞 표면과 거리가 같은 후보도 와야 하므로 시작을 여유만큼 당긴다. 정확한 앞뒤는 모은 쪽이
    // 거른다. 근평면은 여유 없이 잘라도 되는 값이라 모은 쪽에 맡긴다.
    double start = 0.0;
    if (after != nullptr) {
        NearestContext context;
        context.trace = trace_;
        context.ray = &ray;
        context.largestTranslation = largestTranslation_;
        start = math::Max(after->distance - SearchSlack(context, *after), 0.0);
    }

    BakeVisibleCollector collector(*trace_, ray, after);
    FindNearest(ray, collector, static_cast<float>(start));
    return collector.Finish();
}

BakeShadow CpuRayScene::TraceShadow(const BakeRay& ray, BakeRayKind kind) const noexcept {
    using namespace CpuRayScene_cpp;
    BakeShadowCollector collector(*trace_, ray, kind);
    ShadowContext context;
    rtcInitRayQueryContext(&context);
    context.collector = &collector;
    RTCOccludedArguments arguments;
    rtcInitOccludedArguments(&arguments);
    arguments.context = &context;
    arguments.filter = &FilterShadow;
    RTCRay query = MakeRay(ray);
    rtcOccluded1(scene_, &query, &arguments);
    return collector.Finish();
}

} // namespace rocks::ignis
