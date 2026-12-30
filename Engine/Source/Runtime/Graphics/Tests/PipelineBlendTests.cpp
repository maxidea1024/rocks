#include <Base/InitializerList.h>
#include <Graphics/DeviceCaps.h>
#include <Graphics/DeviceTypes.h>
#include <TestSupport/Test.h>

// dual-source 블렌드 규칙(Docs/Design/Renderer 32.12절 RS9d1)이다: 계수 Source1*은 색 대상 하나
// (번호 0)에서만 받고(ValidatePipelineDesc — InvalidArgument), 장치 기능 dualSourceBlend가 없으면
// Unsupported다(CheckPipelineFeatures — 다른 계수로 바꾸지 않는다).
using namespace rocks;
namespace pipeline_blend_tests_file {

using namespace rocks::graphics;

ColorTargetBlend DualSourceBlend() noexcept {
    ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = BlendFactor::One;
    blend.destinationColor = BlendFactor::Source1Color;
    blend.sourceAlpha = BlendFactor::One;
    blend.destinationAlpha = BlendFactor::Source1Alpha;
    return blend;
}

TEST(PipelineBlend_DualSourceNeedsOneColorTarget) {
    PipelineDesc desc;
    desc.blend[0] = DualSourceBlend();
    CHECK(ValidatePipelineDesc(desc).IsOk());
    // Source1 계수 넷 모두 받는다.
    for (BlendFactor factor : {BlendFactor::Source1Color, BlendFactor::InverseSource1Color,
                               BlendFactor::Source1Alpha, BlendFactor::InverseSource1Alpha}) {
        PipelineDesc single;
        single.blend[0].enable = true;
        single.blend[0].sourceColor = factor;
        CHECK(ValidatePipelineDesc(single).IsOk());
    }

    // 색 대상 둘: 대상 0이 dual이어도, 대상 1이 dual이어도 거부한다.
    PipelineDesc two = desc;
    two.colorTargetCount = 2;
    two.colorFormats[1] = PixelFormat::RGBA8Unorm;
    CHECK(ValidatePipelineDesc(two).Error() == ErrorCode::InvalidArgument);
    two.blend[0] = ColorTargetBlend{};
    two.blend[1] = DualSourceBlend();
    CHECK(ValidatePipelineDesc(two).Error() == ErrorCode::InvalidArgument);
    // 끈 블렌드의 계수는 읽지 않는다.
    two.blend[1].enable = false;
    CHECK(ValidatePipelineDesc(two).IsOk());
    // 모르는 계수 번호는 여전히 거부한다.
    PipelineDesc unknown;
    unknown.blend[0].enable = true;
    unknown.blend[0].sourceColor =
        static_cast<BlendFactor>(static_cast<uint8>(BlendFactor::InverseSource1Alpha) + 1);
    CHECK(ValidatePipelineDesc(unknown).Error() == ErrorCode::InvalidArgument);
}

TEST(PipelineBlend_DualSourceNeedsDeviceFeature) {
    DeviceCaps caps;
    caps.limits.colorAttachments = 8;
    caps.features.independentBlend = true;
    PipelineDesc desc;
    desc.blend[0] = DualSourceBlend();
    CHECK(CheckPipelineFeatures(caps, desc).Error() == ErrorCode::Unsupported);
    caps.features.dualSourceBlend = true;
    CHECK(CheckPipelineFeatures(caps, desc).IsOk());
    // 보통 블렌드는 기능과 무관하다.
    caps.features.dualSourceBlend = false;
    desc.blend[0].destinationColor = BlendFactor::InverseSourceAlpha;
    desc.blend[0].destinationAlpha = BlendFactor::InverseSourceAlpha;
    CHECK(CheckPipelineFeatures(caps, desc).IsOk());
}

} // namespace pipeline_blend_tests_file
