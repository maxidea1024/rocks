#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/ScreenSpaceReflections.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// RS11a 동적 GI·반사 방식 결정과 간접광 배율 시험이다(Docs/Design/Renderer 35.2절 — UE
// CommitIndirectLightingState·View IndirectLightingColorScale): 결정 표(요청 넷 × RayScene 유무 —
// 낮춤 순서·사유), 광선 추적 반사(RayScene 9.2.1절), 배율 셋(색 × 세기, Radia 결정이면 정적 배율
// 0), 반사 None의 SSR 끔, view 검사· View 상수, 낮춤 경고는 (축, 요청)마다 한 번.
using namespace rocks;

namespace indirect_lighting_tests_file {

namespace {

constexpr char GiWarning[] =
    "Dynamic global illumination method {Method} is not available ({Reason}); "
    "views use method {Used} instead";
constexpr char ReflectionWarning[] =
    "Reflection method {Method} is not available ({Reason}); views use method {Used} instead";

// Warning 템플릿을 세는 sink다(Manual 모드에서 Pump로 받는다).
class IndirectWarningCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning) {
            const StringView text = event.messageTemplate;
            gi += text == StringView(GiWarning) ? 1u : 0u;
            reflection += text == StringView(ReflectionWarning) ? 1u : 0u;
        }

        return Result<void>::Success();
    }

    uint32 gi = 0;
    uint32 reflection = 0;
};

render::PostSettings PostWith(render::DynamicGiMethod gi,
                              render::ReflectionMethod reflection) noexcept {
    render::PostSettings post;
    post.dynamicGlobalIlluminationMethod = gi;
    post.reflectionMethod = reflection;
    return post;
}

bool SameScale(const Vec3& value, float x, float y, float z) noexcept {
    return value.x == x && value.y == y && value.z == z;
}

} // namespace

// 렌더러가 구현을 알리기 전에는 모든 동적 GI가 None으로 낮춰지고, Radia·RayTraced 반사는
// ScreenSpace로 낮춰진다. None과 ScreenSpace는 그대로다.
TEST(IndirectLighting_ResolveLowersUnavailableMethods) {
    using render::DynamicGiMethod;
    using render::IndirectLightingLowering;
    using render::ReflectionMethod;
    const struct {
        DynamicGiMethod gi;
        bool rayScene;
        DynamicGiMethod resolved;
        IndirectLightingLowering reason;
    } giCases[] = {
        {DynamicGiMethod::None, false, DynamicGiMethod::None, IndirectLightingLowering::None},
        {DynamicGiMethod::VoxelConeTracing, false, DynamicGiMethod::None,
         IndirectLightingLowering::NotImplemented},
        {DynamicGiMethod::Radia, true, DynamicGiMethod::None,
         IndirectLightingLowering::NotImplemented},
        {DynamicGiMethod::RayTraced, false, DynamicGiMethod::None,
         IndirectLightingLowering::NotImplemented},
        {DynamicGiMethod::RayTraced, true, DynamicGiMethod::None,
         IndirectLightingLowering::NotImplemented}};
    for (const auto& entry : giCases) {
        const render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(
            PostWith(entry.gi, ReflectionMethod::ScreenSpace), render::RenderPath::Deferred,
            {entry.rayScene});
        CHECK(resolved.requestedGi == entry.gi);
        CHECK(resolved.gi == entry.resolved);
        CHECK(resolved.giLowering == entry.reason);
    }

    const struct {
        ReflectionMethod reflection;
        bool rayScene;
        ReflectionMethod resolved;
        IndirectLightingLowering reason;
    } reflectionCases[] = {
        {ReflectionMethod::None, false, ReflectionMethod::None, IndirectLightingLowering::None},
        {ReflectionMethod::ScreenSpace, false, ReflectionMethod::ScreenSpace,
         IndirectLightingLowering::None},
        {ReflectionMethod::Radia, false, ReflectionMethod::ScreenSpace,
         IndirectLightingLowering::NotImplemented},
        {ReflectionMethod::RayTraced, true, ReflectionMethod::ScreenSpace,
         IndirectLightingLowering::NotImplemented}};
    for (const auto& entry : reflectionCases) {
        const render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(
            PostWith(DynamicGiMethod::None, entry.reflection), render::RenderPath::Deferred,
            {entry.rayScene});
        CHECK(resolved.requestedReflection == entry.reflection);
        CHECK(resolved.reflection == entry.resolved);
        CHECK(resolved.reflectionLowering == entry.reason);
    }

    // 기본 요청은 GI 없음·SSR이다(지금 동작).
    const render::IndirectLightingResolution defaults = render::ResolveIndirectLightingMethods(
        render::PostSettings{}, render::RenderPath::Deferred, {});
    CHECK(defaults.gi == DynamicGiMethod::None &&
          defaults.reflection == ReflectionMethod::ScreenSpace);
    CHECK(defaults.giLowering == IndirectLightingLowering::None &&
          defaults.reflectionLowering == IndirectLightingLowering::None);
}

// Radia를 못 쓰는 사유는 구현 → 장치 → 거리장 순서고 GI와 반사가 같다(37.5a절 RDD8). 다 갖추면
// 그대로 쓴다. 반사만 아직 구현되지 않았으면 GI만 쓴다(37.5m절 6).
TEST(IndirectLighting_RadiaReasonOrder) {
    using render::DynamicGiMethod;
    using render::IndirectLightingLowering;
    using render::ReflectionMethod;
    const struct {
        bool implemented;
        bool device;
        bool fields;
        IndirectLightingLowering reason;
    } cases[] = {{false, true, true, IndirectLightingLowering::NotImplemented},
                 {true, false, false, IndirectLightingLowering::NoDeviceSupport},
                 {true, true, false, IndirectLightingLowering::NoMeshDistanceFields},
                 {true, true, true, IndirectLightingLowering::None}};
    for (const auto& entry : cases) {
        render::IndirectLightingCaps caps;
        caps.radiaImplemented = entry.implemented;
        caps.radiaDevice = entry.device;
        caps.meshDistanceFields = entry.fields;
        caps.radiaReflectionsImplemented = entry.implemented;
        const render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(
            PostWith(DynamicGiMethod::Radia, ReflectionMethod::Radia), render::RenderPath::Deferred,
            caps);
        const bool usable = entry.reason == IndirectLightingLowering::None;
        CHECK(resolved.giLowering == entry.reason && resolved.reflectionLowering == entry.reason);
        CHECK(resolved.gi == (usable ? DynamicGiMethod::Radia : DynamicGiMethod::None));
        CHECK(resolved.reflection ==
              (usable ? ReflectionMethod::Radia : ReflectionMethod::ScreenSpace));
    }

    render::IndirectLightingCaps caps;
    caps.radiaImplemented = caps.radiaDevice = caps.meshDistanceFields = true;
    const render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(
        PostWith(DynamicGiMethod::Radia, ReflectionMethod::Radia), render::RenderPath::Deferred,
        caps);
    CHECK(resolved.gi == DynamicGiMethod::Radia &&
          resolved.giLowering == IndirectLightingLowering::None);
    CHECK(resolved.reflection == ReflectionMethod::ScreenSpace &&
          resolved.reflectionLowering == IndirectLightingLowering::NotImplemented);
}

// Radia 반사는 켜져 있고, 결정된 GI가 Radia이고, Deferred view일 때만 쓴다(37.5o절 6.4).
TEST(IndirectLighting_RadiaReflectionNeedsRadiaAndDeferred) {
    using render::DynamicGiMethod;
    using render::IndirectLightingLowering;
    using render::ReflectionMethod;
    using render::RenderPath;
    const struct {
        DynamicGiMethod gi;
        RenderPath path;
        bool enabled;
        IndirectLightingLowering reason;
    } cases[] = {
        {DynamicGiMethod::Radia, RenderPath::Deferred, true, IndirectLightingLowering::None},
        {DynamicGiMethod::Radia, RenderPath::ForwardPlus, true,
         IndirectLightingLowering::NeedsDeferredPath},
        {DynamicGiMethod::None, RenderPath::Deferred, true,
         IndirectLightingLowering::NeedsRadiaGlobalIllumination},
        {DynamicGiMethod::VoxelConeTracing, RenderPath::ForwardPlus, true,
         IndirectLightingLowering::NeedsRadiaGlobalIllumination},
        {DynamicGiMethod::Radia, RenderPath::Deferred, false, IndirectLightingLowering::TurnedOff}};
    for (const auto& entry : cases) {
        render::IndirectLightingCaps caps;
        caps.radiaImplemented = caps.radiaDevice = caps.meshDistanceFields = true;
        caps.voxelConeTracingImplemented = caps.voxelConeTracingDevice = true;
        caps.radiaReflectionsImplemented = true;
        caps.radiaReflectionsEnabled = entry.enabled;
        const render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(
            PostWith(entry.gi, ReflectionMethod::Radia), entry.path, caps);
        CHECK(resolved.gi == entry.gi);
        CHECK(resolved.reflectionLowering == entry.reason);
        CHECK(resolved.reflection == (entry.reason == IndirectLightingLowering::None
                                          ? ReflectionMethod::Radia
                                          : ReflectionMethod::ScreenSpace));
    }

    // GI를 요청했어도 낮춰져 Radia가 아니면 반사도 쓰지 못한다. 사유는 같은 것이다.
    render::IndirectLightingCaps caps;
    caps.radiaImplemented = caps.radiaDevice = caps.radiaReflectionsImplemented = true;
    const render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(
        PostWith(DynamicGiMethod::Radia, ReflectionMethod::Radia), RenderPath::Deferred, caps);
    CHECK(resolved.reflectionLowering == IndirectLightingLowering::NoMeshDistanceFields);
}

// 광선 추적 반사는 간접광의 방식을 보지 않는다. 못 쓰는 사유는 구현 → 광선 장면 → 히트의 머티리얼 →
// 설정 → 렌더 경로 순서다(RayScene 9.2.1절).
TEST(IndirectLighting_RayTracedReflectionReasonOrder) {
    using render::DynamicGiMethod;
    using render::IndirectLightingLowering;
    using render::ReflectionMethod;
    using render::RenderPath;
    const struct {
        bool implemented;
        bool rayScene;
        bool hitMaterials;
        bool enabled;
        RenderPath path;
        IndirectLightingLowering reason;
    } cases[] = {
        {false, false, false, false, RenderPath::ForwardPlus,
         IndirectLightingLowering::NotImplemented},
        {true, false, false, false, RenderPath::ForwardPlus, IndirectLightingLowering::NoRayScene},
        {true, true, false, false, RenderPath::ForwardPlus,
         IndirectLightingLowering::NoHitMaterials},
        {true, true, true, false, RenderPath::ForwardPlus, IndirectLightingLowering::TurnedOff},
        {true, true, true, true, RenderPath::ForwardPlus,
         IndirectLightingLowering::NeedsDeferredPath},
        {true, true, true, true, RenderPath::Deferred, IndirectLightingLowering::None}};
    const DynamicGiMethod methods[] = {DynamicGiMethod::None, DynamicGiMethod::VoxelConeTracing,
                                       DynamicGiMethod::Radia};
    for (const auto& entry : cases) {
        render::IndirectLightingCaps caps;
        caps.radiaReflectionsImplemented = entry.implemented;
        caps.rayScene = entry.rayScene;
        caps.hitMaterials = entry.hitMaterials;
        caps.radiaReflectionsEnabled = entry.enabled;
        for (const DynamicGiMethod gi : methods) {
            const render::IndirectLightingResolution resolved =
                render::ResolveIndirectLightingMethods(PostWith(gi, ReflectionMethod::RayTraced),
                                                       entry.path, caps);
            CHECK(resolved.requestedReflection == ReflectionMethod::RayTraced);
            CHECK(resolved.reflectionLowering == entry.reason);
            CHECK(resolved.reflection == (entry.reason == IndirectLightingLowering::None
                                              ? ReflectionMethod::RayTraced
                                              : ReflectionMethod::ScreenSpace));
        }
    }

    CHECK(render::TracesReflections(ReflectionMethod::Radia) &&
          render::TracesReflections(ReflectionMethod::RayTraced));
    CHECK(!render::TracesReflections(ReflectionMethod::None) &&
          !render::TracesReflections(ReflectionMethod::ScreenSpace));
}

// 광선을 쏘지 못하면 쓸 수 있는 Radia 반사로, 그것도 안 되면 화면 공간 반사로 바꾼다.
TEST(IndirectLighting_RayTracedReflectionFallsBackToRadia) {
    using render::DynamicGiMethod;
    using render::IndirectLightingLowering;
    using render::ReflectionMethod;
    render::IndirectLightingCaps caps;
    caps.radiaImplemented = caps.radiaDevice = caps.meshDistanceFields = true;
    caps.radiaReflectionsImplemented = true;
    const auto resolve = [&caps](DynamicGiMethod gi) noexcept {
        return render::ResolveIndirectLightingMethods(PostWith(gi, ReflectionMethod::RayTraced),
                                                      render::RenderPath::Deferred, caps);
    };
    CHECK(resolve(DynamicGiMethod::Radia).reflection == ReflectionMethod::Radia);
    CHECK(resolve(DynamicGiMethod::Radia).reflectionLowering ==
          IndirectLightingLowering::NoRayScene);
    CHECK(resolve(DynamicGiMethod::None).reflection == ReflectionMethod::ScreenSpace);

    caps.rayScene = true;
    CHECK(resolve(DynamicGiMethod::Radia).reflection == ReflectionMethod::Radia);
    CHECK(resolve(DynamicGiMethod::Radia).reflectionLowering ==
          IndirectLightingLowering::NoHitMaterials);

    // 설정이 끄면 Radia 반사도 함께 꺼진다.
    caps.hitMaterials = true;
    caps.radiaReflectionsEnabled = false;
    CHECK(resolve(DynamicGiMethod::Radia).reflection == ReflectionMethod::ScreenSpace);
}

// 광선 추적 GI를 못 쓰는 사유는 구현 → 광선 장면 → 히트의 머티리얼 → 설정 순서다. 렌더 경로는 보지
// 않는다. 쓸 수 없으면 Radia로 낮추고, 설정으로 끈 것은 바꾸지 않는다(RayScene 9.3.1절).
TEST(IndirectLighting_RayTracedGiReasonOrder) {
    using render::DynamicGiMethod;
    using render::IndirectLightingLowering;
    const struct {
        bool implemented;
        bool rayScene;
        bool hitMaterials;
        bool enabled;
        DynamicGiMethod resolved;
        IndirectLightingLowering reason;
    } cases[] = {
        {false, false, false, false, DynamicGiMethod::Radia,
         IndirectLightingLowering::NotImplemented},
        {true, false, false, false, DynamicGiMethod::Radia, IndirectLightingLowering::NoRayScene},
        {true, true, false, false, DynamicGiMethod::Radia,
         IndirectLightingLowering::NoHitMaterials},
        {true, true, true, false, DynamicGiMethod::None, IndirectLightingLowering::TurnedOff},
        {true, true, true, true, DynamicGiMethod::RayTraced, IndirectLightingLowering::None}};
    for (const auto& entry : cases) {
        render::IndirectLightingCaps caps;
        caps.radiaImplemented = caps.radiaDevice = caps.meshDistanceFields = true;
        caps.rayTracedGiImplemented = entry.implemented;
        caps.rayScene = entry.rayScene;
        caps.hitMaterials = entry.hitMaterials;
        caps.rayTracedGiEnabled = entry.enabled;
        for (const render::RenderPath path :
             {render::RenderPath::Deferred, render::RenderPath::ForwardPlus}) {
            const render::IndirectLightingResolution resolved =
                render::ResolveIndirectLightingMethods(
                    PostWith(DynamicGiMethod::RayTraced, render::ReflectionMethod::ScreenSpace),
                    path, caps);
            CHECK(resolved.requestedGi == DynamicGiMethod::RayTraced);
            CHECK(resolved.gi == entry.resolved);
            CHECK(resolved.giLowering == entry.reason);
        }
    }

    // surface cache를 읽는 Radia 반사는 이 방식과 함께 쓰지 못한다.
    render::IndirectLightingCaps caps;
    caps.radiaImplemented = caps.radiaDevice = caps.meshDistanceFields = true;
    caps.radiaReflectionsImplemented = caps.rayTracedGiImplemented = true;
    caps.rayScene = caps.hitMaterials = true;
    const render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(
        PostWith(DynamicGiMethod::RayTraced, render::ReflectionMethod::Radia),
        render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::RayTraced);
    CHECK(resolved.reflection == render::ReflectionMethod::ScreenSpace &&
          resolved.reflectionLowering == IndirectLightingLowering::NeedsRadiaGlobalIllumination);
    CHECK(render::GathersIndirectDiffuse(DynamicGiMethod::Radia) &&
          render::GathersIndirectDiffuse(DynamicGiMethod::RayTraced));
    CHECK(!render::GathersIndirectDiffuse(DynamicGiMethod::None) &&
          !render::GathersIndirectDiffuse(DynamicGiMethod::VoxelConeTracing));
}

// 설정으로 끈 Radia는 voxel cone tracing으로 바꾸지 않는다(37.5q절 RDD145). 없는 광선 추적에서 낮출
// 때도 같다.
TEST(IndirectLighting_TurnedOffRadiaIsNotReplaced) {
    using render::DynamicGiMethod;
    using render::IndirectLightingLowering;
    render::IndirectLightingCaps caps;
    caps.radiaImplemented = caps.radiaDevice = caps.meshDistanceFields = true;
    caps.voxelConeTracingImplemented = caps.voxelConeTracingDevice = true;
    caps.radiaReflectionsImplemented = caps.rayTracedGiImplemented = true;
    caps.radiaEnabled = false;
    render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(
        PostWith(DynamicGiMethod::Radia, render::ReflectionMethod::Radia),
        render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::None);
    CHECK(resolved.giLowering == IndirectLightingLowering::TurnedOff);
    CHECK(resolved.reflection == render::ReflectionMethod::ScreenSpace);
    CHECK(resolved.reflectionLowering == IndirectLightingLowering::TurnedOff);

    resolved = render::ResolveIndirectLightingMethods(
        PostWith(DynamicGiMethod::RayTraced, render::ReflectionMethod::ScreenSpace),
        render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::None);
    CHECK(resolved.giLowering == IndirectLightingLowering::NoRayScene);

    // 다른 방식을 고른 view는 그대로다.
    resolved = render::ResolveIndirectLightingMethods(
        PostWith(DynamicGiMethod::VoxelConeTracing, render::ReflectionMethod::ScreenSpace),
        render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::VoxelConeTracing);
}

// 배율 셋은 색 × 세기(음수 세기는 0)다. 결정된 GI가 Radia면 정적 diffuse만 0이고, 정적 반사는
// 방식과 상관없이 그대로다(37.5o절 RDD134).
TEST(IndirectLighting_ScalesFollowColorIntensityAndRadia) {
    render::PostSettings post;
    post.indirectLightingColor[0] = 0.5f;
    post.indirectLightingColor[1] = 1.0f;
    post.indirectLightingColor[2] = 2.0f;
    post.indirectLightingIntensity = 2.0f;
    render::IndirectLightingResolution resolved =
        render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred, {});
    render::IndirectLightingScales scales = render::ComputeIndirectLightingScales(post, resolved);
    CHECK(SameScale(scales.indirect, 1.0f, 2.0f, 4.0f));
    CHECK(SameScale(scales.precomputedDiffuse, 1.0f, 2.0f, 4.0f));
    CHECK(SameScale(scales.precomputedSpecular, 1.0f, 2.0f, 4.0f));

    resolved.gi = render::DynamicGiMethod::Radia;
    scales = render::ComputeIndirectLightingScales(post, resolved);
    CHECK(SameScale(scales.precomputedDiffuse, 0.0f, 0.0f, 0.0f));
    CHECK(SameScale(scales.precomputedSpecular, 1.0f, 2.0f, 4.0f));
    resolved.reflection = render::ReflectionMethod::Radia;
    scales = render::ComputeIndirectLightingScales(post, resolved);
    CHECK(SameScale(scales.precomputedSpecular, 1.0f, 2.0f, 4.0f));
    CHECK(SameScale(scales.indirect, 1.0f, 2.0f, 4.0f));

    post.indirectLightingIntensity = -1.0f;
    scales = render::ComputeIndirectLightingScales(post, render::IndirectLightingResolution{});
    CHECK(SameScale(scales.indirect, 0.0f, 0.0f, 0.0f));
}

// 동적 확산 GI를 그리는 view의 상수다: 라이트맵 배율만 0이 되고, 구운 하늘빛은 동적으로 바뀐다.
// 라이트맵 화소가 구운 간접광을 유지하는 형식에서는 그 화소에만 하늘빛을 더하지 않는다.
TEST(IndirectLighting_DynamicDiffuseReplacesBakedLighting) {
    render::IndirectLightingResolution resolved;
    CHECK(!render::DynamicGiReplacesBakedDiffuse(resolved));
    resolved.gi = render::DynamicGiMethod::VoxelConeTracing;
    CHECK(!render::DynamicGiReplacesBakedDiffuse(resolved));
    resolved.gi = render::DynamicGiMethod::Radia;
    CHECK(render::DynamicGiReplacesBakedDiffuse(resolved));
    resolved.gi = render::DynamicGiMethod::RayTraced;
    CHECK(render::DynamicGiReplacesBakedDiffuse(resolved));

    render::ViewConstants constants;
    constants.indirectLightingColorScale = {1.0f, 2.0f, 3.0f, 0.0f};
    constants.precomputedIndirectLightingColorScale = {1.0f, 2.0f, 3.0f, 4.0f};
    constants.precomputedIndirectSpecularColorScale = {5.0f, 6.0f, 7.0f, 0.0f};
    render::TurnOffBakedDiffuse(constants);
    const shader::ShaderFloat4& baked = constants.precomputedIndirectLightingColorScale;
    CHECK(baked.x == 0.0f && baked.y == 0.0f && baked.z == 0.0f && baked.w == 4.0f);
    CHECK(constants.indirectLightingColorScale.y == 2.0f &&
          constants.precomputedIndirectSpecularColorScale.y == 6.0f);

    using Diffuse = render::RenderSkyLightDiffuse;
    const Diffuse all[] = {Diffuse::Dynamic, Diffuse::Baked, Diffuse::BakedInLightmap};
    for (const Diffuse mode : all) {
        CHECK(render::SkyLightDiffuseWithDynamicGi(mode, false) == Diffuse::Dynamic);
        CHECK(render::SkyLightDiffuseWithDynamicGi(mode, true) ==
              (mode == Diffuse::Dynamic ? Diffuse::Dynamic : Diffuse::BakedInLightmap));
    }
}

// 반사 방식 None이면 SSR 등급이 Off다(UE ReflectionMethod != None).
TEST(IndirectLighting_ReflectionNoneTurnsScreenSpaceReflectionsOff) {
    render::PostSettings post;
    CHECK(render::SelectScreenSpaceReflectionQuality(post,
                                                     render::DefaultScreenSpaceReflectionQuality) !=
          render::ScreenSpaceReflectionQuality::Off);
    post.reflectionMethod = render::ReflectionMethod::None;
    CHECK(render::SelectScreenSpaceReflectionQuality(post,
                                                     render::DefaultScreenSpaceReflectionQuality) ==
          render::ScreenSpaceReflectionQuality::Off);
    post.reflectionMethod = render::ReflectionMethod::Radia;
    CHECK(render::SelectScreenSpaceReflectionQuality(post,
                                                     render::DefaultScreenSpaceReflectionQuality) !=
          render::ScreenSpaceReflectionQuality::Off);
}

// view 검사는 모르는 방식과 유한하지 않은 색·세기를 거부하고, view는 결정을 싣고 View 상수는 배율을
// 싣는다.
TEST(IndirectLighting_ViewCarriesResolutionAndScales) {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.renderSize = IntVec2(32, 32);
    desc.bufferSize = IntVec2(32, 32);
    desc.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::Radia;
    desc.post.indirectLightingIntensity = 0.5f;
    auto made = render::MakeRenderView(desc);
    REQUIRE(made);
    const render::IndirectLightingResolution resolved =
        render::ResolveIndirectLightingMethods(made.Value().post, made.Value().renderPath, {});
    CHECK(resolved.requestedGi == render::DynamicGiMethod::Radia);
    CHECK(resolved.gi == render::DynamicGiMethod::None);
    render::ViewConstants constants;
    render::FillViewConstants(made.Value(), made.Value(), 1, constants);
    CHECK(constants.indirectLightingColorScale.x == 0.5f &&
          constants.precomputedIndirectLightingColorScale.y == 0.5f &&
          constants.precomputedIndirectSpecularColorScale.z == 0.5f);
    CHECK((constants.viewFlags & render::ViewFlagRadiaGather) == 0);

    // 렌더러가 정한 결과가 화면의 확산 간접광을 구하는 방식이면 표지가 켜지고 라이트맵의 배율이
    // 0이다.
    for (const render::DynamicGiMethod gathers :
         {render::DynamicGiMethod::Radia, render::DynamicGiMethod::RayTraced}) {
        made.Value().indirectLighting.gi = gathers;
        render::FillViewConstants(made.Value(), made.Value(), 1, constants);
        CHECK((constants.viewFlags & render::ViewFlagRadiaGather) != 0);
        CHECK(constants.indirectLightingColorScale.x == 0.5f &&
              constants.precomputedIndirectLightingColorScale.y == 0.0f &&
              constants.precomputedIndirectSpecularColorScale.z == 0.5f);
    }

    render::ViewDesc bad = desc;
    bad.post.reflectionMethod =
        static_cast<render::ReflectionMethod>(render::LastReflectionMethod + 1);
    CHECK(render::ValidateViewDesc(bad) != nullptr);
    bad = desc;
    bad.post.dynamicGlobalIlluminationMethod =
        static_cast<render::DynamicGiMethod>(render::LastDynamicGiMethod + 1);
    CHECK(render::ValidateViewDesc(bad) != nullptr);
    bad = desc;
    bad.post.indirectLightingIntensity = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(bad) != nullptr);
    bad = desc;
    bad.post.indirectLightingColor[1] = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(bad) != nullptr);
}

// 렌더러는 낮춘 (축, 요청)마다 Warning을 한 번 남긴다(같은 요청이 다음 프레임·다른 view에 와도 다시
// 남기지 않고, 다른 요청은 따로 남긴다).
TEST(IndirectLighting_RendererWarnsOncePerLoweredRequest) {
    SystemAllocator allocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope drained(reset);
    }

    IndirectWarningCapture capture;
    LogSystem logs(allocator, config);
    REQUIRE(logs.Start() && logs.AddSink(capture));
    LogInstallScope installed(logs);
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    render::ViewDesc views[2];
    for (uint32 index = 0; index < 2; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].renderSize = IntVec2(32, 32);
        views[index].bufferSize = IntVec2(32, 32);
        views[index].post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::Radia;
        views[index].post.reflectionMethod = render::ReflectionMethod::RayTraced;
    }

    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{3, 1, 0};
    packet.views = Span<const render::ViewDesc>(views, 2);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    (void)logs.Pump();
    CHECK(capture.gi == 1 && capture.reflection == 1);

    views[1].post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::VoxelConeTracing;
    views[1].post.reflectionMethod = render::ReflectionMethod::Radia;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    (void)logs.Pump();
    CHECK(capture.gi == 2 && capture.reflection == 2);
}

} // namespace indirect_lighting_tests_file
