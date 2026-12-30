#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/UiHdrOutput.h>

// HDR 창 출력 설정 시험이다(Docs/Design/Renderer 51.8.17절).

namespace rocks::ui {

namespace ui_hdr_output_tests_file {

// 꺼진 설정은 나머지 값과 상관없이 모두 같다. 켠 설정은 범위 밖 값을 거부한다.
TEST(UiCore_HdrOutputNormalizesAndRejects) {
    UiHdrOutputSettings off;
    off.paperWhiteNits = 400.0f;
    off.blend = UiHdrBlend::Linear;
    auto normalized = NormalizeUiHdrOutput(off);
    REQUIRE(normalized);
    CHECK(normalized.Value() == UiHdrOutputSettings{});

    UiHdrOutputSettings on;
    on.enabled = true;
    on.encoding = UiHdrEncoding::ScRgb;
    on.uiLevel = 0.0f;
    normalized = NormalizeUiHdrOutput(on);
    REQUIRE(normalized);
    CHECK(normalized.Value() == on);

    UiHdrOutputSettings bad = on;
    bad.encoding = UiHdrEncoding::Count;
    CHECK(NormalizeUiHdrOutput(bad).Error() == ErrorCode::InvalidArgument);
    bad = on;
    bad.transfer = UiHdrTransfer::Count;
    CHECK(!NormalizeUiHdrOutput(bad));
    bad = on;
    bad.blend = UiHdrBlend::Count;
    CHECK(!NormalizeUiHdrOutput(bad));
    bad = on;
    bad.paperWhiteNits = 0.0f;
    CHECK(!NormalizeUiHdrOutput(bad));
    bad = on;
    bad.uiNits = platform::PlatformMath::QuietNaN<float>();
    CHECK(!NormalizeUiHdrOutput(bad));
    bad = on;
    bad.uiLevel = -1.0f;
    CHECK(!NormalizeUiHdrOutput(bad));
}

// 설정이 정말 바뀔 때만 창을 다시 그리게 한다.
TEST(UiCore_RendererCountsHdrOutputChanges) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    UiHdrOutputSettings settings;
    settings.paperWhiteNits = 300.0f;
    REQUIRE(renderer.SetHdrOutput(settings));
    CHECK(renderer.OutputRevision() == 0);

    settings.enabled = true;
    REQUIRE(renderer.SetHdrOutput(settings));
    REQUIRE(renderer.SetHdrOutput(settings));
    CHECK(renderer.OutputRevision() == 1);
    CHECK(renderer.HdrOutput() == settings);

    UiHdrOutputSettings bad = settings;
    bad.uiNits = -1.0f;
    CHECK(!renderer.SetHdrOutput(bad));
    CHECK(renderer.OutputRevision() == 1);
    CHECK(renderer.HdrOutput() == settings);

    REQUIRE(renderer.SetHdrOutput({}));
    CHECK(renderer.OutputRevision() == 2);
}

} // namespace ui_hdr_output_tests_file

} // namespace rocks::ui
