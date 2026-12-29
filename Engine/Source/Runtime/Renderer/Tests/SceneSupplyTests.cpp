#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RenderView.h>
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

// 원점에서 +X를 보는 view다. 사각형은 버퍼 (64, 32)에 있다.
render::RenderView NormalTestView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{1, 1};
    desc.nearPlane = 10.0;
    desc.viewRectMin = IntVec2(64, 32);
    desc.renderSize = IntVec2(1280, 720);
    desc.bufferSize = IntVec2(1600, 900);
    desc.outputSize = IntVec2(1280, 720);
    auto view = render::MakeRenderView(desc);
    CHECK(view.IsOk());
    return view ? view.Value() : render::RenderView{};
}

// 픽셀 중심의 시선이 평면 dot(normal, p) = distance와 만나는 점의 device Z다.
double PlaneDeviceZ(const render::RenderView& view, const Vec2d& pixel, const Vec3d& normal,
                    double distance) noexcept {
    const double x = (pixel.x - 64.0) / 1280.0 * 2.0 - 1.0;
    const double y = 1.0 - (pixel.y - 32.0) / 720.0 * 2.0;
    const Vec4d world = view.clipToTranslatedWorld.TransformVector4(Vec4d(x, y, 0.5, 1.0));
    const Vec3d ray(world.x / world.w, world.y / world.w, world.z / world.w);
    const Vec3d hit = ray * (distance / Dot(normal, ray));
    const Vec4d clip = view.translatedWorldToClip.TransformVector4(Vec4d(hit.x, hit.y, hit.z, 1.0));
    return clip.z / clip.w;
}

render::SceneDepthNeighborhood PlaneDepths(const render::RenderView& view, const Vec2d& pixel,
                                           const Vec3d& normal, double distance) noexcept {
    render::SceneDepthNeighborhood depths;
    depths.center = PlaneDeviceZ(view, pixel, normal, distance);
    depths.left = PlaneDeviceZ(view, pixel - Vec2d(1.0, 0.0), normal, distance);
    depths.right = PlaneDeviceZ(view, pixel + Vec2d(1.0, 0.0), normal, distance);
    depths.up = PlaneDeviceZ(view, pixel - Vec2d(0.0, 1.0), normal, distance);
    depths.down = PlaneDeviceZ(view, pixel + Vec2d(0.0, 1.0), normal, distance);
    return depths;
}

} // namespace

// 깊이로 되살린 면 법선이다(53.7절). 기운 평면은 어느 픽셀에서나 정확하고, 다른 면에 걸친 이웃과
// view 밖 이웃은 결과를 바꾸지 않는다.
TEST(SceneSupply_GeometricNormalFromDepth) {
    const render::RenderView view = NormalTestView();
    const render::SceneSupplyView supply = OffsetView();
    const auto near3 = [](const Vec3d& a, const Vec3d& b) noexcept {
        return (a - b).Length() <= 1.0e-5;
    };
    // 카메라(원점, +X)를 향한 평면이라 법선의 x가 음수다.
    const Vec3d normals[] = {Vec3d(-1.0, 0.0, 0.0), Vec3d(-0.8, 0.6, 0.0), Vec3d(-0.6, 0.0, 0.8),
                             Vec3d(-0.48, -0.64, 0.6)};
    for (const Vec3d& normal : normals) {
        for (const Vec2d& pixel : {Vec2d(704.5, 392.5), Vec2d(900.5, 500.5)}) {
            const render::SceneDepthNeighborhood depths = PlaneDepths(view, pixel, normal, -500.0);
            CHECK(near3(
                render::SceneGeometricNormal(pixel, depths, view.clipToTranslatedWorld, supply),
                normal));
        }
    }

    // 깊이 경계: 오른쪽·아래 이웃이 멀리 있는 면이면 왼쪽·위를 쓴다.
    const Vec2d pixel(500.5, 300.5);
    render::SceneDepthNeighborhood edge = PlaneDepths(view, pixel, normals[1], -500.0);
    edge.right = 0.0;
    edge.down = 0.0;
    CHECK(near3(render::SceneGeometricNormal(pixel, edge, view.clipToTranslatedWorld, supply),
                normals[1]));
    // view 왼쪽 위 모서리: 밖의 값은 읽지 않는다(가운데와 같아도 고르지 않는다).
    const Vec2d corner(64.5, 32.5);
    render::SceneDepthNeighborhood border = PlaneDepths(view, corner, normals[1], -500.0);
    border.left = border.center;
    border.up = border.center;
    border.hasLeft = false;
    border.hasUp = false;
    CHECK(near3(render::SceneGeometricNormal(corner, border, view.clipToTranslatedWorld, supply),
                normals[1]));
    // 오른쪽 아래 모서리도 같다.
    const Vec2d last(1343.5, 751.5);
    render::SceneDepthNeighborhood end = PlaneDepths(view, last, normals[3], -500.0);
    end.right = end.center;
    end.down = end.center;
    end.hasRight = false;
    end.hasDown = false;
    CHECK(near3(render::SceneGeometricNormal(last, end, view.clipToTranslatedWorld, supply),
                normals[3]));
}

// 깊이 사본은 OpenGL 계열에서 attachment와 읽는 텍스처가 같을 때만 필요하다(53.7절).
TEST(SceneSupply_DepthReadNeedsCopy) {
    CHECK(render::SceneDepthReadNeedsCopy(graphics::Backend::OpenGL, true));
    CHECK(!render::SceneDepthReadNeedsCopy(graphics::Backend::OpenGL, false));
    for (graphics::Backend backend : {graphics::Backend::D3D11, graphics::Backend::D3D12,
                                      graphics::Backend::Vulkan, graphics::Backend::Metal}) {
        CHECK(!render::SceneDepthReadNeedsCopy(backend, true));
    }
}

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

    // SceneDepth·CustomDepth·AmbientOcclusion(24 — 화면 AO)·CustomStencil(25)은 네 채널 복제(UE
    // float → float4), SeparateTranslucency는 1이다. GBuffer가 없는 자리(0 표본 — Forward+
    // view의 1×1 검정)의 WorldNormal(8)은 UE 대체 값 (−1, −1, −1, 0)이다.
    render::SceneTextureLookupInputs inputs;
    inputs.sceneDepth = 350.0;
    inputs.customDepth = 1.0e6;
    inputs.ambientOcclusion = 0.625;
    const Vec4d depth = render::SceneTextureLookupValue(1u, inputs);
    CHECK(Near(depth.x, 350.0) && Near(depth.y, 350.0) && Near(depth.z, 350.0) &&
          Near(depth.w, 350.0));
    const Vec4d custom = render::SceneTextureLookupValue(13u, inputs);
    CHECK(Near(custom.x, 1.0e6) && Near(custom.w, 1.0e6));
    const Vec4d separate = render::SceneTextureLookupValue(9u, inputs);
    CHECK(Near(separate.x, 1.0) && Near(separate.w, 1.0));
    const Vec4d occlusion = render::SceneTextureLookupValue(24u, inputs);
    CHECK(Near(occlusion.x, 0.625) && Near(occlusion.w, 0.625));
    const Vec4d stencil = render::SceneTextureLookupValue(25u, inputs);
    CHECK(Near(stencil.x, 0.0) && Near(stencil.w, 0.0));
    inputs.customStencil = 200.0;
    const Vec4d written = render::SceneTextureLookupValue(25u, inputs);
    CHECK(Near(written.x, 200.0) && Near(written.w, 200.0));
    const Vec4d normal = render::SceneTextureLookupValue(8u, inputs);
    CHECK(Near(normal.x, -1.0) && Near(normal.y, -1.0) && Near(normal.z, -1.0) &&
          Near(normal.w, 0.0));
}

// GBuffer id 해독(28.7.1절 RS5f2a — UE DecodeGBufferData(bGetNormalizedNormal
// 거짓)·SceneTextureLookup 비-Substrate 갈래)이다. 기대값은 손 계산이다.
TEST(SceneSupply_GBufferLookupMatchesUnrealDecode) {
    // DefaultLit(1): 법선 A = (0.75, 0.5, 1)이라 n = (0.5, 0, 1)(길이 √1.25 — 정규화하지 않는다),
    // metallic 0.25, specular 0.5, roughness 0.75, base (0.8, 0.4, 0.2), AO 0.5, D는 모델이 아니라
    // 읽지 않는다.
    render::SceneGBufferSample lit;
    lit.a = Vec4d(0.75, 0.5, 1.0, 0.0);
    lit.b = Vec4d(0.25, 0.5, 0.75, 1.0 / 255.0);
    lit.c = Vec4d(0.8, 0.4, 0.2, 0.5);
    lit.d = Vec4d(0.9, 0.9, 0.9, 0.9);
    const Vec4d normal = render::SceneGBufferLookupValue(8u, lit);
    CHECK(Near(normal.x, 0.5) && Near(normal.y, 0.0) && Near(normal.z, 1.0) && Near(normal.w, 0.0));
    // diffuse = base × (1 − 0.25), F0 = lerp(0.08 × 0.5, base, 0.25) = 0.04 + (base − 0.04) × 0.25.
    const Vec4d diffuse = render::SceneGBufferLookupValue(2u, lit);
    CHECK(Near(diffuse.x, 0.6) && Near(diffuse.y, 0.3) && Near(diffuse.z, 0.15) &&
          Near(diffuse.w, 0.0));
    const Vec4d specularColor = render::SceneGBufferLookupValue(3u, lit);
    CHECK(Near(specularColor.x, 0.23) && Near(specularColor.y, 0.13) &&
          Near(specularColor.z, 0.08));
    const Vec4d baseColor = render::SceneGBufferLookupValue(5u, lit);
    CHECK(Near(baseColor.x, 0.8) && Near(baseColor.z, 0.2) && Near(baseColor.w, 0.0));
    CHECK(Near(render::SceneGBufferLookupValue(6u, lit).w, 0.5));
    CHECK(Near(render::SceneGBufferLookupValue(7u, lit).y, 0.25));
    CHECK(Near(render::SceneGBufferLookupValue(11u, lit).z, 0.75));
    CHECK(Near(render::SceneGBufferLookupValue(12u, lit).x, 0.5));
    // D 모델이 아니면 customData는 0이다(Opacity 10·SubsurfaceColor 4).
    CHECK(Near(render::SceneGBufferLookupValue(10u, lit).x, 0.0));
    CHECK(Near(render::SceneGBufferLookupValue(4u, lit).w, 0.0));
    const Vec4d modelColor = render::SceneGBufferLookupValue(22u, lit);
    CHECK(Near(modelColor.x, 0.1) && Near(modelColor.y, 1.0) && Near(modelColor.z, 0.1) &&
          Near(modelColor.w, 1.0));
    const Vec4d modelId = render::SceneGBufferLookupValue(23u, lit);
    CHECK(Near(modelId.x, 1.0) && Near(modelId.y, 0.0));
    const Vec4d storedSpecular = render::SceneGBufferLookupValue(27u, lit);
    CHECK(Near(storedSpecular.x, 0.5) && Near(storedSpecular.z, 0.5) &&
          Near(storedSpecular.w, 0.0));
    // WorldTangent 29·Anisotropy 30·IsFirstPerson 31은 0이다(GBuffer F·선택 출력 mask 없음).
    CHECK(Near(render::SceneGBufferLookupValue(29u, lit).x, 0.0));
    CHECK(Near(render::SceneGBufferLookupValue(30u, lit).x, 0.0));
    CHECK(Near(render::SceneGBufferLookupValue(31u, lit).x, 0.0));

    // Subsurface(2): IsSubsurfaceModel이라 SubsurfaceColor = (D.rgb², D.a), Opacity = D.a다.
    render::SceneGBufferSample subsurface = lit;
    subsurface.b.w = 2.0 / 255.0;
    subsurface.d = Vec4d(0.5, 0.25, 1.0, 0.4);
    const Vec4d subsurfaceColor = render::SceneGBufferLookupValue(4u, subsurface);
    CHECK(Near(subsurfaceColor.x, 0.25) && Near(subsurfaceColor.y, 0.0625) &&
          Near(subsurfaceColor.z, 1.0) && Near(subsurfaceColor.w, 0.4));
    CHECK(Near(render::SceneGBufferLookupValue(10u, subsurface).y, 0.4));

    // ClearCoat(4): D 모델이지만 IsSubsurfaceModel이 아니라 SubsurfaceColor = customData 그대로다.
    render::SceneGBufferSample clearCoat = lit;
    clearCoat.b.w = 4.0 / 255.0;
    clearCoat.d = Vec4d(0.6, 0.3, 0.0, 0.0);
    const Vec4d coat = render::SceneGBufferLookupValue(4u, clearCoat);
    CHECK(Near(coat.x, 0.6) && Near(coat.y, 0.3) && Near(coat.w, 0.0));
    const Vec4d coatColor = render::SceneGBufferLookupValue(22u, clearCoat);
    CHECK(Near(coatColor.x, 0.1) && Near(coatColor.y, 0.4) && Near(coatColor.z, 0.4));

    // Eye(9): metallic은 0이 되고 Stored 값(specular)은 그대로다 — diffuse = base.
    render::SceneGBufferSample eye = lit;
    eye.b.w = 9.0 / 255.0;
    CHECK(Near(render::SceneGBufferLookupValue(7u, eye).x, 0.0));
    CHECK(Near(render::SceneGBufferLookupValue(2u, eye).x, 0.8));

    // 검정(GBuffer 없음 — UE SystemTextures.Black 대체): WorldNormal (−1, −1, −1, 0), Unlit 색
    // (0.1, 0.1, 0.2, 1), 나머지 0.
    const render::SceneGBufferSample black;
    const Vec4d blackColor = render::SceneGBufferLookupValue(22u, black);
    CHECK(Near(blackColor.x, 0.1) && Near(blackColor.y, 0.1) && Near(blackColor.z, 0.2) &&
          Near(blackColor.w, 1.0));
    CHECK(Near(render::SceneGBufferLookupValue(8u, black).x, -1.0));
    CHECK(Near(render::SceneGBufferLookupValue(5u, black).x, 0.0));
    CHECK(Near(render::SceneGBufferLookupValue(23u, black).x, 0.0));

    // 표 밖 번호는 흰색이고, GBuffer mask는 UE GetGBufferMask다(SceneDepth 1·AO 24는 아니다).
    const Vec3d white = render::SceneShadingModelColor(14u);
    CHECK(Near(white.x, 1.0) && Near(white.y, 1.0) && Near(white.z, 1.0));
    const Vec3d substrate = render::SceneShadingModelColor(12u);
    CHECK(Near(substrate.x, 1.0) && Near(substrate.y, 1.0) && Near(substrate.z, 0.0));
    CHECK(render::SceneTextureIdReadsGBuffer(8u) && render::SceneTextureIdReadsGBuffer(21u) &&
          render::SceneTextureIdReadsGBuffer(28u) && render::SceneTextureIdReadsGBuffer(31u));
    CHECK(!render::SceneTextureIdReadsGBuffer(1u) && !render::SceneTextureIdReadsGBuffer(9u) &&
          !render::SceneTextureIdReadsGBuffer(13u) && !render::SceneTextureIdReadsGBuffer(24u) &&
          !render::SceneTextureIdReadsGBuffer(25u) && !render::SceneTextureIdReadsGBuffer(40u));
    // traits 집합(usedSceneTextures): GBuffer id 하나라도 있으면 참이다(Forward+ Warning).
    CHECK(render::SceneTexturesReadGBuffer((1u << 1) | (1u << 8)));
    CHECK(render::SceneTexturesReadGBuffer(1u << 31));
    CHECK(!render::SceneTexturesReadGBuffer((1u << 1) | (1u << 9) | (1u << 13) | (1u << 24)));
    CHECK(!render::SceneTexturesReadGBuffer(0u));
    // AO id(24)만 화면 AO를 묶게 한다.
    CHECK(render::SceneTexturesReadAmbientOcclusion((1u << 1) | (1u << 24)));
    CHECK(!render::SceneTexturesReadAmbientOcclusion((1u << 1) | (1u << 8) | (1u << 25)));
    CHECK(!render::SceneTexturesReadAmbientOcclusion(0u));
    // custom depth(13)와 custom stencil(25)은 따로 묶는다(51.9.5절 PP6b).
    CHECK(render::SceneTexturesReadCustomDepth(1u << 13));
    CHECK(!render::SceneTexturesReadCustomDepth((1u << 1) | (1u << 25)));
    CHECK(render::SceneTexturesReadCustomStencil(1u << 25));
    CHECK(!render::SceneTexturesReadCustomStencil((1u << 13) | (1u << 24)));
}

// 렌더 타깃 byte → GPU Load 값이다(A RGB10A2, C sRGB).
TEST(SceneSupply_GBufferSampleOfTexels) {
    render::GBufferTexels texels;
    // r 1023, g 0, b 512, a 3.
    texels.a = 1023u | (0u << 10) | (512u << 20) | (3u << 30);
    texels.b[0] = 255;
    texels.b[1] = 51;
    texels.b[3] = 1;
    texels.c[0] = 255;
    texels.c[1] = 0;
    texels.c[3] = 128;
    texels.d[2] = 255;
    const render::SceneGBufferSample sample = render::SceneGBufferSampleOf(texels);
    CHECK(Near(sample.a.x, 1.0) && Near(sample.a.y, 0.0) && Near(sample.a.z, 512.0 / 1023.0) &&
          Near(sample.a.w, 1.0));
    CHECK(Near(sample.b.x, 1.0) && Near(sample.b.y, 0.2) && Near(sample.b.w, 1.0 / 255.0));
    // sRGB 255 → 1, 0 → 0, alpha는 선형 128/255다.
    CHECK(math::Abs(sample.c.x - 1.0) <= 1.0e-4 && Near(sample.c.y, 0.0) &&
          Near(sample.c.w, 128.0 / 255.0));
    CHECK(Near(sample.d.z, 1.0) && Near(sample.d.x, 0.0));
    // 구운 조명이 있는 view는 c의 알파가 간접 조도라서 MaterialAO가 1이다(Renderer 30.6.8절 RS7e3).
    constexpr uint32 MaterialAoId = 12;
    CHECK(Near(render::SceneGBufferLookupValue(MaterialAoId, sample).x, 128.0 / 255.0));
    CHECK(render::SceneGBufferLookupValue(MaterialAoId, render::SceneGBufferSampleOf(texels, true))
              .x == 1.0);
}

// DBuffer clear 값(decal이 없는 texel·1×1 기본 셋)은 세 색인 모두 (0, 0, 0, 1)이다(28.7.2절 — B
// 법선은 128/255 × 2 − 256/255 = 정확히 0).
TEST(SceneSupply_DBufferLookupClearValue) {
    render::SceneDBufferTexels texels;
    const uint8 normalZero = 128;
    const uint8 opaque = 255;
    texels.a[3] = opaque;
    texels.b[0] = normalZero;
    texels.b[1] = normalZero;
    texels.b[2] = normalZero;
    texels.b[3] = opaque;
    texels.c[3] = opaque;
    const render::SceneDBufferSample fromTexels = render::SceneDBufferSampleOf(texels);
    const render::SceneDBufferSample cleared;
    for (uint32 index = 0; index < 3; ++index) {
        for (const render::SceneDBufferSample* sample : {&fromTexels, &cleared}) {
            const Vec4d value = render::SceneDBufferLookupValue(index, *sample, true);
            CHECK(value.x == 0.0 && value.y == 0.0 && value.z == 0.0 && value.w == 1.0);
        }
    }
}

// 색인별 값(UE MaterialExpressionDBufferTextureLookup·DecodeDBufferData), 없는 색인과 수신 끔은
// (0, 0, 0, 1), A는 sRGB 해독이다.
TEST(SceneSupply_DBufferLookupValues) {
    render::SceneDBufferTexels texels;
    // A: sRGB 255·0·188, alpha 64.
    texels.a[0] = 255;
    texels.a[1] = 0;
    texels.a[2] = 188;
    texels.a[3] = 64;
    // B: 법선 255 → 254/255, 128 → 0, 0 → −256/255, alpha 191.
    texels.b[0] = 255;
    texels.b[1] = 128;
    texels.b[2] = 0;
    texels.b[3] = 191;
    // C: metallic 51, specular 102, roughness 230, alpha 13.
    texels.c[0] = 51;
    texels.c[1] = 102;
    texels.c[2] = 230;
    texels.c[3] = 13;
    const render::SceneDBufferSample sample = render::SceneDBufferSampleOf(texels);
    const Vec4d color = render::SceneDBufferLookupValue(0, sample, true);
    // sRGB 188 → ((188/255 + 0.055) ÷ 1.055)^2.4 ≈ 0.50289.
    CHECK(math::Abs(color.x - 1.0) <= 1.0e-4 && Near(color.y, 0.0) &&
          math::Abs(color.z - 0.50289) <= 1.0e-4 && Near(color.w, 64.0 / 255.0));
    const Vec4d normal = render::SceneDBufferLookupValue(1, sample, true);
    CHECK(Near(normal.x, 254.0 / 255.0) && normal.y == 0.0 && Near(normal.z, -256.0 / 255.0) &&
          Near(normal.w, 191.0 / 255.0));
    // 색인 2는 (roughness, metallic, specular, opacity) 순이다.
    const Vec4d surface = render::SceneDBufferLookupValue(2, sample, true);
    CHECK(Near(surface.x, 230.0 / 255.0) && Near(surface.y, 0.2) && Near(surface.z, 0.4) &&
          Near(surface.w, 13.0 / 255.0));
    for (const Vec4d& none : {render::SceneDBufferLookupValue(3, sample, true),
                              render::SceneDBufferLookupValue(0, sample, false),
                              render::SceneDBufferLookupValue(1, sample, false),
                              render::SceneDBufferLookupValue(2, sample, false)}) {
        CHECK(none.x == 0.0 && none.y == 0.0 && none.z == 0.0 && none.w == 1.0);
    }
}

} // namespace scene_supply_tests_file
