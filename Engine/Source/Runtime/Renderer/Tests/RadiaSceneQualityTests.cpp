#include <Renderer/RadiaSceneQuality.h>
#include <TestSupport/Test.h>

// view의 설정에서 surface cache 조명의 값을 정하는 시험이다(Docs/Design/Renderer 37.5m절 7).
using namespace rocks;
using namespace rocks::render;

TEST(RadiaSceneQuality_CombinesTheViews) {
    const RadiaSettings settings;
    CHECK(RadiaSceneQualityOf(settings, {}) == RadiaSceneQuality{});
    PostRadiaSettings views[2];
    CHECK(RadiaSceneQualityOf(settings, Span<const PostRadiaSettings>(views, 2)) ==
          RadiaSceneQuality{});

    views[0].sceneLightingQuality = 2.0f;
    views[0].maxTraceDistance = 5000.0f;
    views[0].diffuseColorBoost = 1.5f;
    views[1].sceneLightingQuality = 4.0f;
    views[1].sceneLightingUpdateSpeed = 3.0f;
    views[1].maxTraceDistance = 9000.0f;
    views[1].diffuseColorBoost = 3.0f;
    CHECK((RadiaSceneQualityOf(settings, Span<const PostRadiaSettings>(views, 2)) ==
           RadiaSceneQuality{2.0f, 3.0f, 5000.0f, 1.5f}));
}

TEST(RadiaSceneQuality_ClampsTheValues) {
    RadiaSettings settings;
    settings.traceDistanceScale = 0.5f;
    PostRadiaSettings view;
    view.sceneLightingQuality = -1.0f;
    view.sceneLightingUpdateSpeed = 100.0f;
    view.diffuseColorBoost = 9.0f;
    CHECK((RadiaSceneQualityOf(settings, Span<const PostRadiaSettings>(&view, 1)) ==
           RadiaSceneQuality{0.0f, 16.0f, 10000.0f, 4.0f}));
    view.sceneLightingUpdateSpeed = 0.0f;
    view.diffuseColorBoost = 0.0f;
    view.maxTraceDistance = 1.0e8f;
    CHECK((RadiaSceneQualityOf(settings, Span<const PostRadiaSettings>(&view, 1)) ==
           RadiaSceneQuality{0.0f, 0.5f, 1048576.0f, 1.0f}));
}

// 앞층 반사(37.5r절 5)는 설정이나 view가 켜고, 허용을 끄거나 담을 곳이 없으면 없다.
TEST(RadiaSceneQuality_FrontLayerNeedsReflections) {
    RadiaSettings settings;
    PostRadiaSettings view;
    IndirectLightingResolution radia;
    radia.gi = DynamicGiMethod::Radia;
    radia.reflection = ReflectionMethod::Radia;
    CHECK(!WantsRadiaFrontLayer(settings, view, radia));
    view.reflectionFrontLayer = true;
    CHECK(WantsRadiaFrontLayer(settings, view, radia));
    IndirectLightingResolution methods = radia;
    methods.reflection = ReflectionMethod::RayTraced;
    CHECK(WantsRadiaFrontLayer(settings, view, methods));
    methods.reflection = ReflectionMethod::ScreenSpace;
    CHECK(!WantsRadiaFrontLayer(settings, view, methods));
    // 앞층을 담는 볼륨은 간접광이 Radia일 때만 있다.
    methods.reflection = ReflectionMethod::RayTraced;
    methods.gi = DynamicGiMethod::None;
    CHECK(!WantsRadiaFrontLayer(settings, view, methods));
    settings.reflection.frontLayerAllowed = false;
    CHECK(!WantsRadiaFrontLayer(settings, view, radia));
    settings.reflection.frontLayerAllowed = true;
    settings.reflection.frontLayer = true;
    CHECK(WantsRadiaFrontLayer(settings, PostRadiaSettings{}, radia));
    settings.translucency.enabled = false;
    CHECK(!WantsRadiaFrontLayer(settings, view, radia));
}
