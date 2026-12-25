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
// 낮춤 순서·사유), 배율 셋(색 × 세기, Radia 결정이면 정적 배율 0), 반사 None의 SSR 끔, view 검사·
// View 상수, 낮춤 경고는 (축, 요청)마다 한 번.
using namespace rocks;

namespace indirect_lighting_tests_file {

namespace {

constexpr char GiWarning[] =
    "Dynamic global illumination method {Method} is not available ({Reason}); "
    "views render without dynamic global illumination";
constexpr char ReflectionWarning[] =
    "Reflection method {Method} is not available ({Reason}); views use screen space reflections";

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

// GI: None은 그대로, VoxelConeTracing·Radia는 구현 전(None), RayTraced는 RayScene이 없으면 그 사유,
// 있어도 구현 전이다. 반사: None·ScreenSpace는 그대로, Radia·RayTraced는 ScreenSpace로 낮춘다.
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
         IndirectLightingLowering::NoRayScene},
        {DynamicGiMethod::RayTraced, true, DynamicGiMethod::None,
         IndirectLightingLowering::NotImplemented}};
    for (const auto& entry : giCases) {
        const render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(
            PostWith(entry.gi, ReflectionMethod::ScreenSpace), {entry.rayScene});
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
        {ReflectionMethod::RayTraced, false, ReflectionMethod::ScreenSpace,
         IndirectLightingLowering::NoRayScene}};
    for (const auto& entry : reflectionCases) {
        const render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(
            PostWith(DynamicGiMethod::None, entry.reflection), {entry.rayScene});
        CHECK(resolved.requestedReflection == entry.reflection);
        CHECK(resolved.reflection == entry.resolved);
        CHECK(resolved.reflectionLowering == entry.reason);
    }

    // 기본 요청은 GI 없음·SSR이다(지금 동작).
    const render::IndirectLightingResolution defaults =
        render::ResolveIndirectLightingMethods(render::PostSettings{}, {});
    CHECK(defaults.gi == DynamicGiMethod::None &&
          defaults.reflection == ReflectionMethod::ScreenSpace);
    CHECK(defaults.giLowering == IndirectLightingLowering::None &&
          defaults.reflectionLowering == IndirectLightingLowering::None);
}

// 배율 셋은 색 × 세기(음수 세기는 0)이고 결정이 Radia인 축만 정적 배율이 0이다(UE Lumen 규칙).
TEST(IndirectLighting_ScalesFollowColorIntensityAndRadia) {
    render::PostSettings post;
    post.indirectLightingColor[0] = 0.5f;
    post.indirectLightingColor[1] = 1.0f;
    post.indirectLightingColor[2] = 2.0f;
    post.indirectLightingIntensity = 2.0f;
    render::IndirectLightingResolution resolved = render::ResolveIndirectLightingMethods(post, {});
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
    CHECK(SameScale(scales.precomputedSpecular, 0.0f, 0.0f, 0.0f));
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
        render::ResolveIndirectLightingMethods(made.Value().post, {});
    CHECK(resolved.requestedGi == render::DynamicGiMethod::Radia);
    CHECK(resolved.gi == render::DynamicGiMethod::None);
    render::ViewConstants constants;
    render::FillViewConstants(made.Value(), made.Value(), 1, constants);
    CHECK(constants.indirectLightingColorScale.x == 0.5f &&
          constants.precomputedIndirectLightingColorScale.y == 0.5f &&
          constants.precomputedIndirectSpecularColorScale.z == 0.5f);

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
