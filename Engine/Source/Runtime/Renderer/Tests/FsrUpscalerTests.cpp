#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Graphics/DeviceCaps.h>
#include <RenderBase/RenderHandle.h>
#include <Renderer/FsrUpscaler.h>
#include <TestSupport/Test.h>

// FSR 어댑터의 장치 없는 계약 시험이다(Docs/Design/Renderer 50.6절 UP2c·6): 방식, caps(장치 능력
// 넷이 모두 있어야 지원 — GLES 거짓), 비율 범위와 render 크기, 빈 어댑터의 놓기·반납. context
// 자원의 만듦·다시 만듦·반납은 GPU run(UP2e)이 본다.
using namespace rocks;

namespace fsr_upscaler_tests_file {

namespace {

constexpr render::ViewId ViewA{SlotHandle{0, 1}};

graphics::DeviceCaps FsrCapableCaps() noexcept {
    graphics::DeviceCaps caps;
    caps.features.computeShaders = true;
    caps.features.storageImageExtendedFormats = true;
    caps.features.typedUavLoadAdditionalFormats = true;
    caps.features.textureViewRanges = true;
    return caps;
}

} // namespace

TEST(FsrUpscaler_MethodAndCaps) {
    SystemAllocator allocator;
    render::FsrUpscaler fsr(allocator);
    CHECK(fsr.Method() == render::TemporalUpscalerMethod::Fsr);
    const render::UpscalerCaps caps = fsr.QueryCaps(FsrCapableCaps());
    CHECK(caps.supported);
    CHECK(caps.kind == render::UpscalerKind::Temporal);
    CHECK(caps.needsDepth && caps.needsMotion && caps.needsJitter && caps.needsExposure);
    CHECK(caps.hdrInput && caps.internalSharpen);
    CHECK(!caps.propagatesAlpha && !caps.orthographic);
    CHECK(caps.needsPreTranslucencyColor && !caps.composesSeparateTranslucency);
    CHECK(!caps.distortsLens);
    CHECK(caps.minFraction == 1.0f / 3.0f);
    CHECK(caps.maxFraction == 1.0f);
    CHECK(caps.version == render::FsrUpscalerVersion);
}

// 장치 능력 하나라도 없으면 지원이 아니다(OpenGL ES는 확장 형식·typed 읽기가 없다).
TEST(FsrUpscaler_CapsNeedEveryFeature) {
    SystemAllocator allocator;
    render::FsrUpscaler fsr(allocator);
    for (uint32 missing = 0; missing < 4; ++missing) {
        graphics::DeviceCaps caps = FsrCapableCaps();
        caps.features.computeShaders = missing != 0;
        caps.features.storageImageExtendedFormats = missing != 1;
        caps.features.typedUavLoadAdditionalFormats = missing != 2;
        caps.features.textureViewRanges = missing != 3;
        CHECK(!fsr.QueryCaps(caps).supported);
    }

    CHECK(!fsr.QueryCaps(graphics::DeviceCaps{}).supported);
}

// 비율 [1/3, 1]의 render 크기(ceil — 내장 TAAU와 같다)와 범위 밖 거부다.
TEST(FsrUpscaler_Configure) {
    SystemAllocator allocator;
    render::FsrUpscaler fsr(allocator);
    auto performance = fsr.Configure(render::UpscaleConfig{IntVec2(1920, 1080), 0.5f});
    CHECK(performance);
    CHECK(performance.Value().renderSize == IntVec2(960, 540));
    auto ultra = fsr.Configure(render::UpscaleConfig{IntVec2(1920, 1080), 1.0f / 3.0f});
    CHECK(ultra);
    CHECK(ultra.Value().renderSize == IntVec2(640, 360));
    auto native = fsr.Configure(render::UpscaleConfig{IntVec2(1280, 720), 1.0f});
    CHECK(native);
    CHECK(native.Value().renderSize == IntVec2(1280, 720));
    CHECK(!fsr.Configure(render::UpscaleConfig{IntVec2(1920, 1080), 0.25f}));
    CHECK(!fsr.Configure(render::UpscaleConfig{IntVec2(1920, 1080), 1.5f}));
    CHECK(!fsr.Configure(render::UpscaleConfig{IntVec2(0, 1080), 0.5f}));
}

// context가 없으면 놓기·반납은 아무것도 하지 않는다.
TEST(FsrUpscaler_EmptyRetire) {
    SystemAllocator allocator;
    render::FsrUpscaler fsr(allocator);
    fsr.RetireView(ViewA);
    fsr.RetireSceneView(render::RenderSceneId{}, ViewA);
    fsr.ReleaseAll();
    Array<render::RenderHandle> retired(allocator);
    fsr.TakeRetiredHandles(retired);
    CHECK(retired.Size() == 0);
    CHECK(fsr.ContextCount() == 0);
    IntVec2 maxRender;
    IntVec2 upscale;
    CHECK(!fsr.ContextSizes(render::RenderSceneId{}, ViewA, maxRender, upscale));
}

} // namespace fsr_upscaler_tests_file
