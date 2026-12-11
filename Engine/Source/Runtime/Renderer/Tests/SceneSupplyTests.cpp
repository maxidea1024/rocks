#include <Core/Math/MathUtility.h>
#include <Renderer/SceneSupply.h>
#include <TestSupport/Test.h>

// RS5f 반투명 scene 공급 CPU 기준 시험이다(Docs/Design/Renderer 28.7절 — UE
// AddCopySceneColorPass·DecodeSceneColorAndAlpharForMaterialNode·ScreenPositionScaleBias·
// BufferBilinearUVMinMax·CalcScreenUVFromOffsetFraction·ViewportUVToBufferUV·ClampSceneTextureUV·
// SceneTextureLookup). 기대값은 손 계산이다: view 1280×720이 버퍼 1600×900의 (64, 32)에 있다(원점이
// 아니고 버퍼가 view보다 크다). ScaleBias = (0.4, −0.4, 392/900, 704/1600)이다.
using namespace rocks;

namespace scene_supply_tests_file {

namespace {

// Shared/SceneSupplyLayout.h 상수가 float(0.1f·0.25f·0.999f)라 double 손 계산과 float 반올림만큼
// 다르다.
constexpr double Tolerance = 1.0e-6;

render::SceneSupplyView OffsetView() noexcept {
    render::SceneSupplyView view;
    view.renderSize = Vec2d(1280.0, 720.0);
    view.viewRectMin = Vec2d(64.0, 32.0);
    view.bufferSize = Vec2d(1600.0, 900.0);
    return view;
}

bool Near(double actual, double expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

bool Near2(const Vec2d& actual, double x, double y) noexcept {
    return Near(actual.x, x) && Near(actual.y, y);
}

} // namespace

TEST(SceneSupply_EncodeDecodeRoundTrip) {
    // 0 → 0, 10 → 1(범위 끝), 1 → 0.1^0.25, 범위 밖은 UNORM 저장이 1로 자른다(셰이더는 clamp 없이
    // pow).
    const Vec4d encoded = render::EncodeSceneColorCopy(Vec4d(0.0, 10.0, 1.0, 0.25));
    CHECK(Near(encoded.x, 0.0));
    CHECK(Near(encoded.y, 1.0));
    CHECK(Near(encoded.z, 0.5623413251903491));
    // 알파는 장면 a 그대로(UE는 블렌드 상태를 넘기지 않는다) — 저장이 [0, 1]로 자른다.
    CHECK(Near(encoded.w, 0.25));
    const Vec4d clipped = render::EncodeSceneColorCopy(Vec4d(20.0, -1.0, 5.0, 1.5));
    CHECK(Near(clipped.x, 1.0) && Near(clipped.y, 0.0) && Near(clipped.w, 1.0));
    CHECK(Near(render::EncodeSceneColorCopy(Vec4d(0.0, 0.0, 0.0, -0.5)).w, 0.0));

    // 해독 왕복(preExposure 1)과 oneOverPreExposure 배율(preExposure 2 — 해독이 절반).
    const Vec4d decoded = render::DecodeSceneColorCopy(encoded, 1.0);
    CHECK(Near(decoded.x, 0.0) && Near(decoded.y, 10.0) && Near(decoded.z, 1.0));
    CHECK(Near(decoded.w, 0.25));
    const Vec4d exposed = render::DecodeSceneColorCopy(clipped, 0.5);
    CHECK(Near(exposed.x, 5.0) && Near(exposed.z, 0.5 * 5.0));
    CHECK(Near(exposed.w, 1.0));
}

TEST(SceneSupply_ScaleBiasAndBilinearBounds) {
    const render::SceneSupplyView view = OffsetView();
    const Vec4d scaleBias = render::SceneScreenPositionScaleBias(view);
    CHECK(Near(scaleBias.x, 0.4) && Near(scaleBias.y, -0.4));
    CHECK(Near(scaleBias.z, 392.0 / 900.0) && Near(scaleBias.w, 704.0 / 1600.0));
    const Vec4d bounds = render::SceneBufferBilinearUvMinMax(view);
    CHECK(Near(bounds.x, 64.5 / 1600.0) && Near(bounds.y, 32.5 / 900.0));
    CHECK(Near(bounds.z, 1343.5 / 1600.0) && Near(bounds.w, 751.5 / 900.0));
}

TEST(SceneSupply_ScreenUvFunctions) {
    const render::SceneSupplyView view = OffsetView();
    // clip (0.5, −0.25, ·, 2) = NDC (0.25, −0.125) = view 픽셀 (800, 405) = 버퍼 (864, 437).
    const Vec4d clip(0.5, -0.25, 0.3, 2.0);
    CHECK(Near2(render::SceneScreenAlignedUv(clip, view), 864.0 / 1600.0, 437.0 / 900.0));
    // offset (0.1, 0.05): NDC (0.45, −0.225) — y 성분이 0이 아니어서 NDC Y 부호를 본다.
    CHECK(Near2(render::SceneScreenUvFromOffsetFraction(clip, Vec2d(0.1, 0.05), view),
                0.45 * 0.4 + 704.0 / 1600.0, -0.225 * -0.4 + 392.0 / 900.0));
    // NDC를 ±0.999로 자른다(view 사각형 clamp가 아니다 — UE와 같은 한계).
    CHECK(Near2(
        render::SceneScreenUvFromOffsetFraction(Vec4d(1.0, 1.0, 0.5, 1.0), Vec2d(0.5, -0.5), view),
        0.999 * 0.4 + 704.0 / 1600.0, 0.999 * -0.4 + 392.0 / 900.0));
    // ViewportUVToBufferUV는 자르지 않고, ClampSceneTextureUV가 BufferBilinearUVMinMax로 자른다.
    CHECK(Near2(render::SceneViewportUvToBufferUv(Vec2d(0.0, 0.0), view), 64.0 / 1600.0,
                32.0 / 900.0));
    CHECK(Near2(render::SceneViewportUvToBufferUv(Vec2d(1.0, 1.0), view), 1344.0 / 1600.0,
                752.0 / 900.0));
    CHECK(Near2(render::SceneClampToBufferBilinear(Vec2d(64.0 / 1600.0, 32.0 / 900.0), view),
                64.5 / 1600.0, 32.5 / 900.0));
    CHECK(Near2(render::SceneClampToBufferBilinear(Vec2d(0.9, 0.9), view), 1343.5 / 1600.0,
                751.5 / 900.0));
    CHECK(Near2(render::SceneClampToBufferBilinear(Vec2d(0.5, 0.5), view), 0.5, 0.5));
    // 픽셀 단계 scene texture 기본 uv(SvPositionToBufferUV).
    CHECK(Near2(render::SceneSvPositionToBufferUv(Vec2d(800.5, 450.5), view), 800.5 / 1600.0,
                450.5 / 900.0));
}

TEST(SceneSupply_PointTexelAndLookup) {
    const IntVec2 size(4, 3);
    const IntVec2 middle = render::ScenePointTexel(Vec2d(0.5, 0.5), size);
    CHECK(middle.x == 2 && middle.y == 1);
    const IntVec2 high = render::ScenePointTexel(Vec2d(1.0, 1.0), size);
    CHECK(high.x == 3 && high.y == 2);
    const IntVec2 low = render::ScenePointTexel(Vec2d(-0.1, -0.5), size);
    CHECK(low.x == 0 && low.y == 0);

    // SceneDepth·CustomDepth는 네 채널 복제(UE float → float4), SeparateTranslucency·
    // AmbientOcclusion(24 — 화면 AO가 없는 UE 흰 텍스처)은 1,
    // CustomStencil(25)·GBuffer id(WorldNormal 8)는 0이다.
    const Vec4d depth = render::SceneTextureLookupValue(1u, 350.0, 1.0e6);
    CHECK(Near(depth.x, 350.0) && Near(depth.y, 350.0) && Near(depth.z, 350.0) &&
          Near(depth.w, 350.0));
    const Vec4d custom = render::SceneTextureLookupValue(13u, 350.0, 1.0e6);
    CHECK(Near(custom.x, 1.0e6) && Near(custom.w, 1.0e6));
    const Vec4d separate = render::SceneTextureLookupValue(9u, 350.0, 1.0e6);
    CHECK(Near(separate.x, 1.0) && Near(separate.w, 1.0));
    const Vec4d occlusion = render::SceneTextureLookupValue(24u, 350.0, 1.0e6);
    CHECK(Near(occlusion.x, 1.0) && Near(occlusion.w, 1.0));
    const Vec4d stencil = render::SceneTextureLookupValue(25u, 350.0, 1.0e6);
    CHECK(Near(stencil.x, 0.0) && Near(stencil.w, 0.0));
    const Vec4d normal = render::SceneTextureLookupValue(8u, 350.0, 1.0e6);
    CHECK(Near(normal.x, 0.0) && Near(normal.w, 0.0));
}

} // namespace scene_supply_tests_file
