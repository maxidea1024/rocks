#include "RecordingDevice.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 스왑체인 색 공간의 형식 표와 장치 계약 시험이다(Docs/Design/Renderer 51.8.16절 PP5d2). 실제
// 장치는 Sandbox self-test(SwapChainColorSpaceSelfTest)가 본다.
using namespace rocks;
using namespace rocks::graphics;
using rocks::render::testing::RecordingDevice;

namespace swap_chain_color_space_tests_file {

SystemAllocator& Allocator_() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

SwapChainDesc WindowDesc(SwapChainColorSpace colorSpace) noexcept {
    SwapChainDesc desc;
    desc.surface.window = &Allocator_();
    desc.width = 16;
    desc.height = 16;
    desc.colorSpace = colorSpace;
    return desc;
}

SwapChainDisplay HdrDisplay() noexcept {
    SwapChainDisplay display;
    display.hdr = true;
    display.maxNits = 1400.0f;
    return display;
}

TEST(SwapChainColorSpace_FormatsPerColorSpace) {
    static_assert(SwapChainDesc{}.colorSpace == SwapChainColorSpace::Srgb);
    CHECK(SwapChainFormat(SwapChainColorSpace::Srgb) == PixelFormat::RGBA8UnormSrgb);
    CHECK(SwapChainFormat(SwapChainColorSpace::Hdr10) == PixelFormat::RGB10A2Unorm);
    CHECK(SwapChainFormat(SwapChainColorSpace::ScRgb) == PixelFormat::RGBA16Float);
    // flip model 버퍼는 sRGB 형식이 아니다.
    CHECK(SwapChainBufferFormat(SwapChainColorSpace::Srgb) == PixelFormat::RGBA8Unorm);
    CHECK(SwapChainBufferFormat(SwapChainColorSpace::Hdr10) == PixelFormat::RGB10A2Unorm);
    CHECK(SwapChainBufferFormat(SwapChainColorSpace::ScRgb) == PixelFormat::RGBA16Float);
    // Raw 패스는 버퍼 형식 그대로다. HDR은 셰이더가 부호화하므로 두 encoding이 같다.
    CHECK(SwapChainPassFormat(SwapChainEncoding::Srgb, SwapChainColorSpace::Srgb) ==
          PixelFormat::RGBA8UnormSrgb);
    CHECK(SwapChainPassFormat(SwapChainEncoding::Raw, SwapChainColorSpace::Srgb) ==
          PixelFormat::RGBA8Unorm);
    CHECK(SwapChainPassFormat(SwapChainEncoding::Raw, SwapChainColorSpace::Hdr10) ==
          PixelFormat::RGB10A2Unorm);
    CHECK(SwapChainPassFormat(SwapChainEncoding::Srgb, SwapChainColorSpace::ScRgb) ==
          PixelFormat::RGBA16Float);
    CHECK(IsValidSwapChainColorSpace(SwapChainColorSpace::ScRgb));
    CHECK(!IsValidSwapChainColorSpace(static_cast<SwapChainColorSpace>(3)));
}

TEST(SwapChainColorSpace_CreateAndChange) {
    RecordingDevice device(Allocator_());
    device.SetDisplay(HdrDisplay(), true);
    auto created = device.CreateSwapChain(WindowDesc(SwapChainColorSpace::Hdr10));
    REQUIRE(created);
    const SwapChainHandle swapChain = created.Value();
    CHECK(device.SwapChainColorSpaceOf(swapChain) == SwapChainColorSpace::Hdr10);
    REQUIRE(device.SetSwapChainColorSpace(swapChain, SwapChainColorSpace::ScRgb));
    CHECK(device.SwapChainColorSpaceOf(swapChain) == SwapChainColorSpace::ScRgb);

    auto display = device.QuerySwapChainDisplay(swapChain);
    REQUIRE(display);
    CHECK(display.Value().hdr);
    CHECK(display.Value().maxNits == 1400.0f);
    CHECK(device.ValidationErrorCount() == 0);
}

// 받지 않는 창은 Unsupported이고 앞 색 공간이 남는다. SDR로 바꾸지 않는다.
TEST(SwapChainColorSpace_RefusalKeepsThePreviousColorSpace) {
    RecordingDevice device(Allocator_());
    device.SetDisplay(HdrDisplay(), false);
    CHECK(device.CreateSwapChain(WindowDesc(SwapChainColorSpace::ScRgb)).Error() ==
          ErrorCode::Unsupported);
    auto created = device.CreateSwapChain(WindowDesc(SwapChainColorSpace::Srgb));
    REQUIRE(created);
    for (const SwapChainColorSpace colorSpace :
         {SwapChainColorSpace::Hdr10, SwapChainColorSpace::ScRgb}) {
        CHECK(device.SetSwapChainColorSpace(created.Value(), colorSpace).Error() ==
              ErrorCode::Unsupported);
        CHECK(device.SwapChainColorSpaceOf(created.Value()) == SwapChainColorSpace::Srgb);
    }

    CHECK(device.SetSwapChainColorSpace(created.Value(), SwapChainColorSpace::Srgb));
}

TEST(SwapChainColorSpace_CallRules) {
    RecordingDevice device(Allocator_());
    device.SetDisplay(HdrDisplay(), true);
    const SwapChainColorSpace unknown = static_cast<SwapChainColorSpace>(9);
    CHECK(device.CreateSwapChain(WindowDesc(unknown)).Error() == ErrorCode::InvalidArgument);
    for (const uint32 count : {0u, MinSwapChainBuffers - 1, MaxSwapChainBuffers + 1}) {
        SwapChainDesc odd = WindowDesc(SwapChainColorSpace::Srgb);
        odd.bufferCount = count;
        CHECK(device.CreateSwapChain(odd).Error() == ErrorCode::InvalidArgument);
    }

    auto created = device.CreateSwapChain(WindowDesc(SwapChainColorSpace::Srgb));
    REQUIRE(created);
    const SwapChainHandle swapChain = created.Value();
    CHECK(device.SetSwapChainColorSpace(swapChain, unknown).Error() == ErrorCode::InvalidArgument);

    // 기록 중에는 바꾸지 못하지만 화면은 물을 수 있다.
    REQUIRE(device.BeginFrame(swapChain, {}));
    CHECK(device.SetSwapChainColorSpace(swapChain, SwapChainColorSpace::Hdr10).Error() ==
          ErrorCode::Busy);
    CHECK(device.QuerySwapChainDisplay(swapChain));
    REQUIRE(device.EndFrame());

    // 바꾸면 그리는 중인 프레임을 버린다.
    SwapChainPassDesc open;
    open.swapChain = swapChain;
    open.present = false;
    REQUIRE(device.BeginFrame(open));
    REQUIRE(device.EndFrame());
    REQUIRE(device.SetSwapChainColorSpace(swapChain, SwapChainColorSpace::Hdr10));
    SwapChainPassDesc load;
    load.swapChain = swapChain;
    load.load = LoadAction::Load;
    CHECK(device.BeginFrame(load).Error() == ErrorCode::InvalidArgument);

    device.Retire(swapChain);
    CHECK(device.SetSwapChainColorSpace(swapChain, SwapChainColorSpace::Srgb).Error() ==
          ErrorCode::StaleHandle);
    CHECK(device.QuerySwapChainDisplay(swapChain).Error() == ErrorCode::StaleHandle);
}

} // namespace swap_chain_color_space_tests_file
