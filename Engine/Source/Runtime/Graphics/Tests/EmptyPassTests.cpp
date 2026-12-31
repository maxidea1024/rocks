#include <Graphics/EmptyPass.h>
#include <TestSupport/Test.h>

// 렌더 타깃 없는 패스(RenderBase GX15)의 규칙이다: 범위 검사(CheckEmptyPass)와 색 대상도 깊이도
// 없는 파이프라인(ValidatePipelineDesc·CheckPipelineFeatures).
using namespace rocks;
namespace empty_pass_tests_file {

using namespace rocks::graphics;

TEST(EmptyPass_ExtentRules) {
    DeviceLimits supported;
    supported.emptyPassExtent = 4096;
    const DeviceLimits unsupported;
    CHECK(unsupported.emptyPassExtent == 0);
    const struct {
        const DeviceLimits* limits;
        PassExtent extent;
        bool hasAttachments;
        ErrorCode expected;
    } cases[] = {
        // 0은 렌더 타깃 없는 패스가 아니다(어느 장치에서나, attachment와 함께도 된다).
        {&supported, {0, 0}, false, ErrorCode::None},
        {&unsupported, {0, 0}, true, ErrorCode::None},
        {&supported, {1, 1}, false, ErrorCode::None},
        {&supported, {4096, 4096}, false, ErrorCode::None},
        {&supported, {4097, 1}, false, ErrorCode::Unsupported},
        {&supported, {1, 4097}, false, ErrorCode::Unsupported},
        {&unsupported, {1, 1}, false, ErrorCode::Unsupported},
        // 잘못된 값은 지원하지 않는 장치에서도 InvalidArgument다.
        {&supported, {0, 16}, false, ErrorCode::InvalidArgument},
        {&unsupported, {16, 0}, false, ErrorCode::InvalidArgument},
        {&supported, {16, 16}, true, ErrorCode::InvalidArgument},
    };
    for (const auto& entry : cases) {
        const char* detail = nullptr;
        const Result<void> checked =
            CheckEmptyPass(*entry.limits, entry.extent, entry.hasAttachments, detail);
        CHECK((checked.IsOk() ? ErrorCode::None : checked.Error()) == entry.expected);
        // 이유는 실패일 때만 있다.
        CHECK((detail != nullptr) == (entry.expected != ErrorCode::None));
    }
}

TEST(EmptyPass_PipelineWithoutTargets) {
    PipelineDesc desc;
    desc.colorTargetCount = 0;
    CHECK(ValidatePipelineDesc(desc).IsOk());
    // 표본은 하나다. 깊이가 있으면 여러 표본도 된다.
    desc.sampleCount = 4;
    CHECK(ValidatePipelineDesc(desc).Error() == ErrorCode::InvalidArgument);
    desc.depthFormat = PixelFormat::D32Float;
    CHECK(ValidatePipelineDesc(desc).IsOk());

    // 깊이 없이 깊이 시험을 켤 수 없다.
    desc = {};
    desc.colorTargetCount = 0;
    desc.depthStencil.depthTest = true;
    CHECK(ValidatePipelineDesc(desc).Error() == ErrorCode::InvalidArgument);

    // 장치가 그런 패스를 지원해야 한다. 깊이만 있는 파이프라인은 상관없다.
    DeviceCaps caps;
    caps.features.independentBlend = true;
    desc.depthStencil.depthTest = false;
    CHECK(CheckPipelineFeatures(caps, desc).Error() == ErrorCode::Unsupported);
    caps.limits.emptyPassExtent = 4096;
    CHECK(CheckPipelineFeatures(caps, desc).IsOk());
    caps.limits.emptyPassExtent = 0;
    desc.depthFormat = PixelFormat::D32Float;
    CHECK(CheckPipelineFeatures(caps, desc).IsOk());
}

} // namespace empty_pass_tests_file
