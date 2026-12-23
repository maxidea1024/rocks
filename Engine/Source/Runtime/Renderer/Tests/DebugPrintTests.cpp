#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/DebugPrint.h>
#include <Renderer/HeterogeneousVolumeVoxelGrid.h>
#include <Renderer/RenderView.h>
#include <Renderer/TranslucencyLightingVolumeDebugGpu.h>
#include <TestSupport/Test.h>

// 셰이더 print CPU 시험이다(Docs/Design/Renderer 52.12절 TLV7b1): 설정 자르기, 항목 버퍼 자리·한도
// 줄이기, 글자 크기, 숫자 펼치기, 반투명 조명 볼륨 debug 출력의 요청 수(TLV7b2)다.
using namespace rocks;

namespace debug_print_tests_file {

namespace {

constexpr usize DebugPrintTextCapacity = 32;

// 펼친 글자가 expected와 같은가다.
bool DebugPrintTextIs(const char (&text)[DebugPrintTextCapacity], uint32 count,
                      const char* expected) noexcept {
    uint32 index = 0;
    for (; expected[index] != '\0'; ++index) {
        if (index >= count || text[index] != expected[index]) {
            return false;
        }
    }

    return index == count;
}

bool DebugPrintUintIs(uint32 value, const char* expected) noexcept {
    char text[DebugPrintTextCapacity] = {};
    return DebugPrintTextIs(text, render::DebugPrintFormatUint(value, text), expected);
}

bool DebugPrintFloatIs(float value, uint32 decimals, const char* expected) noexcept {
    char text[DebugPrintTextCapacity] = {};
    return DebugPrintTextIs(text, render::DebugPrintFormatFloat(value, decimals, text), expected);
}

} // namespace

TEST(Renderer_DebugPrintSettingsClamp) {
    render::DebugPrintSettings settings;
    CHECK(!render::ClampDebugPrintSettings(settings));
    CHECK(settings.fontSize == 8 && settings.fontSpacingY == 8 && settings.maxCharacters == 2048);

    settings.fontSize = 0;
    settings.fontSpacingX = -1;
    settings.fontSpacingY = 65;
    settings.maxCharacters = -5;
    settings.maxLines = NumericLimits<int32>::Max();
    settings.maxTriangles = -1;
    CHECK(render::ClampDebugPrintSettings(settings));
    CHECK(settings.fontSize == 1 && settings.fontSpacingX == 0 && settings.fontSpacingY == 64);
    CHECK(settings.maxCharacters == 0 && settings.maxTriangles == 0);
    CHECK(settings.maxLines == static_cast<int32>(render::DebugPrintPrimitiveLimit));
    CHECK(!render::ClampDebugPrintSettings(settings));
}

// 자리 순서는 머리 16 → 문자 4 → 선 8 → 삼각형 12 → glyph 4(문자마다 12)다.
TEST(Renderer_DebugPrintLayout) {
    render::DebugPrintSettings settings;
    settings.maxCharacters = 10;
    settings.maxLines = 4;
    settings.maxTriangles = 3;
    render::DebugPrintRequest request;
    CHECK(!request.enabled);
    request.Add(6, 24, 2);
    request.Add(0, 12, 0);
    CHECK(request.enabled && request.characters == 6 && request.lines == 36 &&
          request.triangles == 2);

    const render::DebugPrintLayout layout = render::MakeDebugPrintLayout(settings, request, 0);
    CHECK(layout.maxCharacters == 16 && layout.maxLines == 40 && layout.maxTriangles == 5);
    CHECK(layout.MaxGlyphs() == 192);
    CHECK(layout.LineBase() == 16 + 64);
    CHECK(layout.TriangleBase() == 80 + 320);
    CHECK(layout.GlyphBase() == 400 + 60);
    CHECK(layout.WordCount() == 460 + 768);

    // 한도와 같으면 그대로고, 넘으면 선 → 삼각형 → 문자 순으로 줄인다.
    CHECK(render::MakeDebugPrintLayout(settings, request, 1228).maxLines == 40);
    const render::DebugPrintLayout lines = render::MakeDebugPrintLayout(settings, request, 1227);
    CHECK(lines.maxLines == 39 && lines.maxTriangles == 5 && lines.maxCharacters == 16);
    const render::DebugPrintLayout triangles = render::MakeDebugPrintLayout(settings, request, 890);
    CHECK(triangles.maxLines == 0 && triangles.maxTriangles == 3 && triangles.maxCharacters == 16);
    CHECK(triangles.WordCount() <= 890);
    const render::DebugPrintLayout characters =
        render::MakeDebugPrintLayout(settings, request, 200);
    CHECK(characters.maxLines == 0 && characters.maxTriangles == 0 &&
          characters.maxCharacters == 3);
    CHECK(characters.WordCount() <= 200);
    const render::DebugPrintLayout header = render::MakeDebugPrintLayout(settings, request, 16);
    CHECK(header.maxCharacters == 0 && header.WordCount() == render::DebugPrintBufferHeaderSize);
}

TEST(Renderer_DebugPrintLayoutLimits) {
    const render::DebugPrintSettings settings;
    render::DebugPrintRequest request;
    const uint64 huge = NumericLimits<uint64>::Max();
    request.Add(huge, huge, huge);
    const render::DebugPrintLayout layout = render::MakeDebugPrintLayout(settings, request, 0);
    CHECK(layout.maxCharacters == render::DebugPrintCharacterLimit);
    CHECK(layout.maxLines == render::DebugPrintPrimitiveLimit);
    CHECK(layout.maxTriangles == render::DebugPrintPrimitiveLimit);

    // 상한이 다 차도 D3D typed 버퍼 원소 한도(2^27) 안이다.
    CHECK(layout.WordCount() < (1u << 27));
}

TEST(Renderer_DebugPrintFont) {
    render::DebugPrintSettings settings;
    settings.fontSpacingX = 2;
    const Vec2 size = render::DebugPrintFontSize(settings, IntVec2(256, 128));
    CHECK(size.x == 8.0f / 256.0f && size.y == 8.0f / 128.0f);
    const Vec2 spacing = render::DebugPrintFontSpacing(settings, IntVec2(256, 128));
    CHECK(spacing.x == 10.0f / 256.0f && spacing.y == 16.0f / 128.0f);
}

TEST(Renderer_DebugPrintFormat) {
    CHECK(DebugPrintUintIs(0, "0"));
    CHECK(DebugPrintUintIs(9, "9"));
    CHECK(DebugPrintUintIs(10, "10"));
    CHECK(DebugPrintUintIs(32768, "32768"));
    CHECK(DebugPrintUintIs(4294967295u, "4294967295"));

    CHECK(DebugPrintFloatIs(0.0f, 5, "0."));
    CHECK(DebugPrintFloatIs(-0.0f, 5, "0."));
    CHECK(DebugPrintFloatIs(1.5f, 5, "1.5"));
    CHECK(DebugPrintFloatIs(-12.25f, 5, "-12.25"));
    CHECK(DebugPrintFloatIs(12.25f, 1, "12.2"));
    CHECK(DebugPrintFloatIs(100.0f, 1, "100."));
    CHECK(DebugPrintFloatIs(0.0625f, 9, "0.0625"));
    CHECK(DebugPrintFloatIs(1.0f / 128.0f, 9, "0.00781"));
    CHECK(DebugPrintFloatIs(platform::PlatformMath::QuietNaN<float>(), 5, "NAN"));
    CHECK(DebugPrintFloatIs(platform::PlatformMath::Infinity<float>(), 5, "INF"));
    CHECK(DebugPrintFloatIs(-platform::PlatformMath::Infinity<float>(), 5, "INF"));
    // 정수부는 2^31 바로 아래에서 멈춘다.
    CHECK(DebugPrintFloatIs(1.0e20f, 0, "2147483520."));

    // 자리가 모자라면 앞만 쓰고 전체 수를 돌려준다.
    char text[2] = {};
    CHECK(render::DebugPrintFormatUint(12345, text) == 5);
    CHECK(text[0] == '1' && text[1] == '2');
}

// 요청은 선 12 × ⌊Dim³ × 0.1⌋, 문자 128이다(UE).
TEST(Renderer_TranslucencyLightingVolumeDebugRequest) {
    render::DebugPrintRequest request;
    render::RequestTranslucencyLightingVolumeDebugPrint(32, request);
    CHECK(request.enabled && request.characters == 128 && request.triangles == 0);
    CHECK(request.lines == 12u * 3276u);
    render::DebugPrintRequest smallest;
    render::RequestTranslucencyLightingVolumeDebugPrint(4, smallest);
    CHECK(smallest.lines == 12u * 6u);
}

// 보이는 voxel 판정(TranslucencyVolumeFrustumCull.rsf와 같은 식)은 카메라 앞 상자를 넣고 뒤·옆
// 상자를 뺀다. near 평면 부호가 옳은지 near 앞뒤 상자로 본다(UE FPlane W 부호 — 이름 있는 차이).
TEST(Renderer_TranslucencyLightingVolumeDebugFrustum) {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(128, 128);
    desc.bufferSize = desc.renderSize;
    const render::RenderView view = render::MakeRenderView(desc).Value();
    Vector4<double> planes[render::HeterogeneousVolumeVoxelGridFrustumPlaneCount];
    render::HeterogeneousVolumeVoxelGridFrustumPlanes(view, planes);
    const auto visible = [&](const Vec3d& center) noexcept {
        return render::HeterogeneousVolumeVoxelGridBoxInFrustum(planes, center,
                                                                Vec3d(1.0, 1.0, 1.0));
    };
    CHECK(visible(Vec3d(100.0, 0.0, 0.0)));
    CHECK(visible(Vec3d(100.0, 99.0, -99.0)));
    CHECK(!visible(Vec3d(100.0, 104.0, 0.0)));
    CHECK(!visible(Vec3d(100.0, 0.0, -104.0)));
    CHECK(visible(Vec3d(9.5, 0.0, 0.0)));
    CHECK(!visible(Vec3d(8.5, 0.0, 0.0)));
    CHECK(!visible(Vec3d(-15.0, 0.0, 0.0)));
}

} // namespace debug_print_tests_file
