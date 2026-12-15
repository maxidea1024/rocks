#include <Graphics/DeviceCaps.h>
#include <Graphics/DeviceTypes.h>
#include <TestSupport/Test.h>

// wireframe 채우기 규칙(Docs/Design/Renderer 42.5c절 RN6c)이다: 모르는 FillMode 값은
// InvalidArgument(ValidatePipelineDesc)이고, 장치 기능 wireframeFill이 없으면 Wireframe은
// Unsupported다(CheckPipelineFeatures — Solid로 바꾸지 않는다).
using namespace rocks;
namespace pipeline_fill_mode_tests_file {

using namespace rocks::graphics;

TEST(PipelineFillMode_UnknownValueRejected) {
    PipelineDesc desc;
    CHECK(desc.raster.fillMode == FillMode::Solid);
    CHECK(ValidatePipelineDesc(desc).IsOk());
    desc.raster.fillMode = FillMode::Wireframe;
    CHECK(ValidatePipelineDesc(desc).IsOk());
    desc.raster.fillMode = static_cast<FillMode>(static_cast<uint8>(FillMode::Wireframe) + 1);
    CHECK(ValidatePipelineDesc(desc).Error() == ErrorCode::InvalidArgument);
}

TEST(PipelineFillMode_WireframeNeedsDeviceFeature) {
    DeviceCaps caps;
    caps.limits.colorAttachments = 8;
    caps.features.independentBlend = true;
    PipelineDesc desc;
    desc.raster.fillMode = FillMode::Wireframe;
    CHECK(CheckPipelineFeatures(caps, desc).Error() == ErrorCode::Unsupported);
    caps.features.wireframeFill = true;
    CHECK(CheckPipelineFeatures(caps, desc).IsOk());
    // Solid는 기능과 무관하다.
    caps.features.wireframeFill = false;
    desc.raster.fillMode = FillMode::Solid;
    CHECK(CheckPipelineFeatures(caps, desc).IsOk());
}

} // namespace pipeline_fill_mode_tests_file
