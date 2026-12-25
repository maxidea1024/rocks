#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Graphics/DeviceCaps.h>
#include <RenderBase/RenderHandle.h>
#include <Renderer/SuperResolutionUpscaler.h>
#include <TestSupport/Test.h>

// temporal super resolution 어댑터의 장치 없는 계약 시험이다(Docs/Design/Renderer 54.2절 9·11항):
// 방식, 능력, 비율 범위와 render 크기, 빈 어댑터의 놓기. 그림은 Sandbox의 장면 TS가 본다.
using namespace rocks;

namespace super_resolution_upscaler_tests_file {

namespace {

constexpr render::ViewId View{SlotHandle{0, 1}};
constexpr uint32 MaxTextureSize = 16384;

graphics::DeviceCaps CapableCaps() noexcept {
    graphics::DeviceCaps caps;
    caps.features.computeShaders = true;
    caps.features.storageImageExtendedFormats = true;
    caps.limits.computeGroupInvocations = 1024;
    caps.limits.computeSharedMemoryBytes = 32768;
    return caps;
}

} // namespace

TEST(SuperResolutionUpscaler_MethodAndCaps) {
    SystemAllocator allocator;
    render::SuperResolutionUpscaler upscaler(allocator, MaxTextureSize);
    CHECK(upscaler.Method() == render::TemporalUpscalerMethod::SuperResolution);
    const render::UpscalerCaps caps = upscaler.QueryCaps(CapableCaps());
    CHECK(caps.supported);
    CHECK(caps.kind == render::UpscalerKind::Temporal);
    CHECK(caps.needsDepth && caps.needsMotion && caps.needsJitter && !caps.needsExposure);
    CHECK(caps.hdrInput && !caps.internalSharpen);
    CHECK(caps.propagatesAlpha && caps.orthographic);
    CHECK(caps.needsPreTranslucencyColor && caps.composesSeparateTranslucency);
    CHECK(caps.distortsLens);
    CHECK(caps.minFraction == 0.25f && caps.maxFraction == 2.0f);
}

// 하나라도 모자라면 지원이 아니다(OpenGL ES는 묶음 thread 128개, 공유 메모리 16 KB까지다).
TEST(SuperResolutionUpscaler_CapsNeedEveryFeature) {
    SystemAllocator allocator;
    render::SuperResolutionUpscaler upscaler(allocator, MaxTextureSize);
    for (uint32 missing = 0; missing < 4; ++missing) {
        graphics::DeviceCaps caps = CapableCaps();
        caps.features.computeShaders = missing != 0;
        caps.features.storageImageExtendedFormats = missing != 1;
        caps.limits.computeGroupInvocations = missing != 2 ? 1024 : 128;
        caps.limits.computeSharedMemoryBytes = missing != 3 ? 32768 : 16384;
        CHECK(!upscaler.QueryCaps(caps).supported);
    }

    CHECK(!upscaler.QueryCaps(graphics::DeviceCaps{}).supported);
}

TEST(SuperResolutionUpscaler_Configure) {
    SystemAllocator allocator;
    render::SuperResolutionUpscaler upscaler(allocator, MaxTextureSize);
    auto half = upscaler.Configure(render::UpscaleConfig{IntVec2(1920, 1080), 0.5f});
    CHECK(half);
    CHECK(half.Value().renderSize == IntVec2(960, 540));
    auto supersampled = upscaler.Configure(render::UpscaleConfig{IntVec2(1280, 720), 2.0f});
    CHECK(supersampled);
    CHECK(supersampled.Value().renderSize == IntVec2(2560, 1440));
    CHECK(!upscaler.Configure(render::UpscaleConfig{IntVec2(1920, 1080), 0.2f}));
    CHECK(!upscaler.Configure(render::UpscaleConfig{IntVec2(1920, 1080), 2.5f}));
    CHECK(!upscaler.Configure(render::UpscaleConfig{IntVec2(0, 1080), 0.5f}));
}

// 이력이 없으면 놓기·반납은 아무것도 하지 않는다.
TEST(SuperResolutionUpscaler_EmptyRetire) {
    SystemAllocator allocator;
    render::SuperResolutionUpscaler upscaler(allocator, MaxTextureSize);
    upscaler.RetireView(View);
    upscaler.RetireSceneView(render::RenderSceneId{}, View);
    upscaler.ReleaseAll();
    Array<render::RenderHandle> retired(allocator);
    upscaler.TakeRetiredHandles(retired);
    CHECK(retired.Size() == 0);
    CHECK(upscaler.HistoryCount() == 0);
    render::SuperResolutionHistoryState state;
    CHECK(!upscaler.HistoryState(render::RenderSceneId{}, View, state));
}

} // namespace super_resolution_upscaler_tests_file
