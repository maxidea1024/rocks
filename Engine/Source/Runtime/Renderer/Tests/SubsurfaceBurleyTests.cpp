#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/SubsurfaceBurley.h>
#include <TestSupport/Test.h>

// RS9b4a 시험이다(Docs/Design/Renderer 32.9.4절): UE Rand3DPCG16·R2Sequence(float 식 — Python 기준
// 값), 반경 근사·Pdf·표본 수·mip 수와 mip texel·Burley 구현 판정·종류 목록·setup 종류 분류의 손
// 계산, PassOne 한 픽셀의 성질(균일 입력 불변, 무효 이웃, opacity lerp, 다른 profile bleed),
// PassTwo history 갱신이다.
using namespace rocks;

namespace subsurface_burley_tests_file {

constexpr double Tolerance = 1.0e-5;
constexpr uint32 AtlasWidth = 66;
constexpr uint32 BleedColumn = 4;

bool Near(double actual, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

// 행 둘의 atlas다: world unit scale 1 mm(인코딩 0.002), albedo 0.5, DMFP 2 mm(인코딩 0.004),
// bleed 0.5, 구현은 행 0 Burley(0)·행 1 Separable(1)이다.
struct TestAtlas {
    Vec4d texels[AtlasWidth * 2];

    TestAtlas() noexcept {
        for (uint32 row = 0; row < 2; ++row) {
            Vec4d* line = texels + row * AtlasWidth;
            line[0] = Vec4d(1.0, 1.0, 1.0, 0.002);
            line[1] = Vec4d(0.5, 0.5, 0.5, 0.5);
            line[2] = Vec4d(0.004, 0.004, 0.004, 0.004);
            line[BleedColumn] = Vec4d(0.5, 0.5, 0.5, row == 0 ? 0.0 : 1.0);
        }
    }

    render::SubsurfaceAtlasView View() const noexcept {
        render::SubsurfaceAtlasView view;
        view.texels = Span<const Vec4d>(texels, AtlasWidth * 2);
        view.width = AtlasWidth;
        view.rows = 2;
        return view;
    }
};

TEST(Renderer_SubsurfaceBurleyRandomMatchesUe) {
    // Python 기준 값(UE RandomPCG.ush Rand3DPCG16 x, MonteCarlo.ush R2Sequence — float 곱, 번호가
    // 2^15를 넘으면 2^-8 단위다).
    CHECK(render::SubsurfaceBurleyPcg16(0, 0, 0) == 7000u);
    CHECK(render::SubsurfaceBurleyPcg16(3, 7, 11) == 48100u);
    CHECK(render::SubsurfaceBurleyPcg16(1919, 1079, 4096) == 59887u);
    CHECK(render::SubsurfaceBurleyPcg16(-1, 5, 2) == 53107u);
    CHECK(render::SubsurfaceBurleyR2(0).x == 0.0f && render::SubsurfaceBurleyR2(0).y == 0.0f);
    CHECK(render::SubsurfaceBurleyR2(1).x == 0.7548776268959045f);
    CHECK(render::SubsurfaceBurleyR2(1).y == 0.5698402523994446f);
    CHECK(render::SubsurfaceBurleyR2(17).x == 0.8329200744628906f);
    CHECK(render::SubsurfaceBurleyR2(17).y == 0.6872844696044922f);
    CHECK(render::SubsurfaceBurleyR2(40000).x == 0.10546875f);
    CHECK(render::SubsurfaceBurleyR2(65599).y == 0.94921875f);
}

TEST(Renderer_SubsurfaceBurleyRadiusPdfAndSampleCount) {
    // d = 2, 난수 0.5: 반경 = 2 × (−0.6 × 0.5 − 2) × ln 0.5 = 3.18848, Pdf = 0.25/2 × (e^(−r/2) +
    // e^(−r/6)).
    const float radius = render::SubsurfaceBurleyRadius(2.0f, 0.5f);
    CHECK(Near(radius, 2.0 * (-0.6 * 0.5 - 2.0) * platform::PlatformMath::Log(0.5) * 1.0, 1.0e-5));
    CHECK(Near(render::SubsurfaceBurleyPdf(radius, 2.0f),
               0.125 * (platform::PlatformMath::Exp(-radius / 2.0) +
                        platform::PlatformMath::Exp(-radius / 6.0)),
               1.0e-5));
    // 난수 0이면 반경 하한 1e-5, 아주 먼 반경의 Pdf는 하한 1e-5다.
    CHECK(render::SubsurfaceBurleyRadius(2.0f, 0.0f) == 0.00001f);
    CHECK(render::SubsurfaceBurleyPdf(1000.0f, 2.0f) == 0.00001f);
    // 표본 수: history 0이면 8, FullRes b ÷ 1e-4(자름) — 0.00325 → 32, 큰 b는 64, HalfRes는 E = g ×
    // 9로 b × E ÷ 1e-4 − E, override는 그 값이다.
    CHECK(render::SubsurfaceBurleySampleCount(Vec4d(), false, 0) == 8u);
    CHECK(render::SubsurfaceBurleySampleCount(Vec4d(), true, 0) == 8u);
    CHECK(render::SubsurfaceBurleySampleCount(Vec4d(0.0, 0.0, 0.00325, 0.0), false, 0) == 32u);
    CHECK(render::SubsurfaceBurleySampleCount(Vec4d(0.0, 0.0, 1.0, 0.0), false, 0) == 64u);
    CHECK(render::SubsurfaceBurleySampleCount(Vec4d(0.0, 1.0, 0.0005, 0.0), true, 0) == 36u);
    CHECK(render::SubsurfaceBurleySampleCount(Vec4d(0.0, 0.0, 1.0, 0.0), false, 5) == 5u);
}

TEST(Renderer_SubsurfaceBurleyMips) {
    // mip 수 = min(6, 1 + ⌊log2 min(extent)⌋), mip 크기 = max(extent >> level, 1).
    CHECK(render::SubsurfaceBurleySetupMipCount(IntVec2(96, 64)) == 6u);
    CHECK(render::SubsurfaceBurleySetupMipCount(IntVec2(5, 3)) == 2u);
    CHECK(render::SubsurfaceBurleySetupMipCount(IntVec2(1, 9)) == 1u);
    CHECK(render::SubsurfaceBurleyMipExtent(IntVec2(95, 63), 3) == IntVec2(11, 7));
    CHECK(render::SubsurfaceBurleyMipExtent(IntVec2(95, 3), 3) == IntVec2(11, 1));
    // 짝수 크기는 2×2 평균, 홀수(5 → 2)는 중심 UV 0.25 → 원본 좌표 0.75: texel 0 × 0.25 + 1 ×
    // 0.75다.
    const Vec4d even[8] = {Vec4d(1, 1, 1, 1), Vec4d(3, 3, 3, 3), Vec4d(5, 5, 5, 5),
                           Vec4d(7, 7, 7, 7), Vec4d(2, 2, 2, 2), Vec4d(4, 4, 4, 4),
                           Vec4d(6, 6, 6, 6), Vec4d(8, 8, 8, 8)};
    const render::SubsurfaceImage evenImage{Span<const Vec4d>(even, 8), IntVec2(4, 2)};
    CHECK(Near(render::SubsurfaceBurleyMipTexel(evenImage, IntVec2(2, 1), IntVec2(0, 0)).x, 2.5));
    CHECK(Near(render::SubsurfaceBurleyMipTexel(evenImage, IntVec2(2, 1), IntVec2(1, 0)).w, 6.5));
    const Vec4d odd[5] = {Vec4d(0, 0, 0, 0), Vec4d(4, 4, 4, 4), Vec4d(8, 8, 8, 8),
                          Vec4d(12, 12, 12, 12), Vec4d(16, 16, 16, 16)};
    const render::SubsurfaceImage oddImage{Span<const Vec4d>(odd, 5), IntVec2(5, 1)};
    CHECK(Near(render::SubsurfaceBurleyMipTexel(oddImage, IntVec2(2, 1), IntVec2(0, 0)).x, 3.0));
    CHECK(Near(render::SubsurfaceBurleyMipTexel(oddImage, IntVec2(2, 1), IntVec2(1, 0)).x, 13.0));
}

TEST(Renderer_SubsurfaceBurleyTypeAndLists) {
    const TestAtlas atlas;
    // 행 0 Burley, 행 1 Separable, atlas 밖 번호는 행 0(Burley)이다.
    CHECK(render::SubsurfaceProfileUsesBurley(atlas.View(), 0));
    CHECK(!render::SubsurfaceProfileUsesBurley(atlas.View(), 1));
    CHECK(render::SubsurfaceProfileUsesBurley(atlas.View(), 200));
    CHECK(render::SubsurfaceProfileNumberOf(1.0 / 255.0) == 1u);
    // 타일 3 × 1: 모두 산란·비 passthrough다. 종류 OR: 타일 0 Burley ∧ in viewport, 타일 1 Burley
    // ∧ Separable ∧ in viewport, 타일 2 Burley만(viewport 밖 — 목록에 넣지 않는다).
    const uint32 flags[3] = {1u, 1u, 1u};
    SystemAllocator allocator;
    render::SubsurfaceTileLists lists(allocator);
    REQUIRE(render::BuildSubsurfaceTileLists(Span<const uint32>(flags, 3), IntVec2(3, 1), lists));
    const uint32 types[3] = {2u | 4u, 1u | 2u | 4u, 2u};
    REQUIRE(
        render::BuildSubsurfaceTileTypeLists(Span<const uint32>(types, 3), IntVec2(3, 1), lists));
    CHECK(lists.counts[render::SubsurfaceTileKindAfis] == 2u);
    CHECK(lists.counts[render::SubsurfaceTileKindSeparable] == 1u);
    CHECK(lists.lists[0] == render::PackSubsurfaceTileCoord(0, 0));
    CHECK(lists.lists[1] == render::PackSubsurfaceTileCoord(1, 0));
    CHECK(lists.lists[3] == render::PackSubsurfaceTileCoord(1, 0));
    CHECK(
        !render::BuildSubsurfaceTileTypeLists(Span<const uint32>(types, 2), IntVec2(3, 1), lists));
}

// 장면 4 × 2(HalfRes는 산란 2 × 1): 픽셀마다 profile 여부·번호를 정한다.
struct TestScene {
    render::SubsurfaceSceneTexel texels[8];

    render::SubsurfaceSceneView View() const noexcept {
        return render::SubsurfaceSceneView{Span<const render::SubsurfaceSceneTexel>(texels, 8),
                                           IntVec2(4, 2)};
    }
};

TEST(Renderer_SubsurfaceBurleySetupClassifiesPixels) {
    const TestAtlas atlas;
    TestScene scene;
    for (render::SubsurfaceSceneTexel& texel : scene.texels) {
        texel.color = Vec4d(1.0, 1.0, 1.0, 1.0);
        texel.depth = 100.0;
        texel.opacity = 1.0;
    }

    // FullRes: (0, 0) Burley profile, (1, 0) Separable profile(행 1), (2, 0) profile 아님.
    scene.texels[0].profile = true;
    scene.texels[1].profile = true;
    scene.texels[1].profileEncoded = 1.0 / 255.0;
    render::SubsurfaceSeparableSettings settings;
    settings.viewport =
        render::ComputeSubsurfaceViewport(IntVec2(0, 0), IntVec2(4, 2), IntVec2(4, 2), false);
    settings.renderSize = IntVec2(4, 2);
    settings.halfRes = false;
    const auto burley = render::SubsurfaceBurleySetupPixel(scene.View(), atlas.View(), settings,
                                                           false, IntVec2(0, 0));
    CHECK(burley.type ==
          (render::SubsurfacePixelTypeBurleyBit | render::SubsurfacePixelTypeInViewportBit));
    CHECK(burley.profileId == 0u && burley.color.w > 0.0);
    const auto separable = render::SubsurfaceBurleySetupPixel(scene.View(), atlas.View(), settings,
                                                              false, IntVec2(1, 0));
    CHECK(separable.type ==
          (render::SubsurfacePixelTypeSeparableBit | render::SubsurfacePixelTypeInViewportBit));
    CHECK(separable.profileId == 1u);
    const auto none = render::SubsurfaceBurleySetupPixel(scene.View(), atlas.View(), settings,
                                                         false, IntVec2(2, 0));
    CHECK(none.type == render::SubsurfacePixelTypeInViewportBit && none.color.w == 0.0);
    // passthrough는 알파를 mask로 바꾼다.
    const auto passthrough = render::SubsurfaceBurleySetupPixel(scene.View(), atlas.View(),
                                                                settings, true, IntVec2(0, 0));
    CHECK(passthrough.color.w == 1.0);
    // HalfRes 산란 픽셀 (0, 0)은 장면 (0..1, 0..1) 넷이다: A(0, 1)·B(1, 1)·C(1, 0)·D(0, 0) 순
    // lerp라 유효한 마지막 표본이 번호를 정한다. (0, 0)·(1, 0)이 유효하면 D(0, 0) — Burley다. D를
    // 지우면 C(1, 0) — Separable이다.
    settings.viewport =
        render::ComputeSubsurfaceViewport(IntVec2(0, 0), IntVec2(4, 2), IntVec2(4, 2), true);
    settings.halfRes = true;
    const auto half = render::SubsurfaceBurleySetupPixel(scene.View(), atlas.View(), settings,
                                                         false, IntVec2(0, 0));
    CHECK((half.type & render::SubsurfacePixelTypeBurleyBit) != 0u && half.profileId == 0u);
    scene.texels[0].profile = false;
    const auto halfSeparable = render::SubsurfaceBurleySetupPixel(scene.View(), atlas.View(),
                                                                  settings, false, IntVec2(0, 0));
    CHECK((halfSeparable.type & render::SubsurfacePixelTypeSeparableBit) != 0u);
    CHECK(halfSeparable.profileId == 1u);
}

// 9 × 9 장면·Setup이다: 모든 픽셀 같은 profile·깊이·법선·색(중심 (4, 4)만 다르게 바꿀 수 있다).
struct UniformBurley {
    static constexpr int32 Side = 9;
    render::SubsurfaceSceneTexel scene[Side * Side];
    Vec4d setup[Side * Side];
    uint32 profileIds[Side * Side] = {};
    render::SubsurfaceImage mip;
    TestAtlas atlas;

    UniformBurley() noexcept {
        for (int32 index = 0; index < Side * Side; ++index) {
            scene[index].profile = true;
            scene[index].opacity = 1.0;
            scene[index].depth = 100.0;
            scene[index].normal = Vec3d(0.0, 0.0, 1.0);
            setup[index] = Vec4d(0.3, 0.5, 0.7, 100.0);
        }

        mip = render::SubsurfaceImage{Span<const Vec4d>(setup, Side * Side), IntVec2(Side, Side)};
    }

    Vec4d Run(float sssScaleX, bool cache) const noexcept {
        render::SubsurfaceBurleyInputs inputs;
        inputs.setupMips = Span<const render::SubsurfaceImage>(&mip, 1);
        inputs.profileIds = Span<const uint32>(profileIds, Side * Side);
        inputs.scene = render::SubsurfaceSceneView{
            Span<const render::SubsurfaceSceneTexel>(scene, Side * Side), IntVec2(Side, Side)};
        inputs.atlas = atlas.View();
        render::SubsurfaceBurleySettings settings;
        settings.viewport = render::ComputeSubsurfaceViewport(IntVec2(0, 0), IntVec2(Side, Side),
                                                              IntVec2(Side, Side), false);
        settings.sssScaleX = sssScaleX;
        settings.frameNumber = 3;
        settings.numSamples = 16;
        settings.profileIdCache = cache;
        return render::SubsurfaceBurleyPixel(inputs, settings, IntVec2(4, 4), nullptr);
    }
};

TEST(Renderer_SubsurfaceBurleyPixelProperties) {
    UniformBurley uniform;
    // 균일 입력이면 정규화 추정이 입력을 그대로 낸다(에너지 보정 1/0.99995만큼 — 상대 1e-4).
    const Vec4d same = uniform.Run(1.0f, false);
    CHECK(Near(same.x, 0.3, 1.0e-4) && Near(same.y, 0.5, 1.0e-4) && Near(same.z, 0.7, 1.0e-4));
    CHECK(same.w == 16.0);
    CHECK(uniform.Run(1.0f, true).x == same.x);
    // 중심 깊이 0이면 0이다.
    uniform.setup[40].w = 0.0;
    CHECK(uniform.Run(1.0f, false).x == 0.0);
    uniform.setup[40].w = 100.0;
    // 이웃이 모두 profile이 아니면(mask 0) 큰 배율에서 표본이 모두 무효라 결과는 중심 가중만큼의
    // 중심 색이다(원래 색보다 어둡다). cache 판은 이웃 Setup 깊이 0으로 같은 무효다.
    for (int32 index = 0; index < UniformBurley::Side * UniformBurley::Side; ++index) {
        if (index != 40) {
            uniform.scene[index].profile = false;
            uniform.setup[index] = Vec4d(0.0, 0.0, 0.0, 0.0);
        }
    }

    const Vec4d isolated = uniform.Run(1000.0f, false);
    CHECK(isolated.x >= 0.0 && isolated.x < 0.15);
    CHECK(uniform.Run(1000.0f, true).x == isolated.x);
    // opacity lerp(UE saturate((opacity − 0.1) ÷ 0.1)): 0.1이면 원래 색 그대로, 0.15면 원래 색과
    // Burley 결과(opacity가 DMFP도 줄인다) 사이다.
    uniform.scene[40].opacity = 0.1;
    CHECK(uniform.Run(1000.0f, false).x == static_cast<double>(0.3f));
    uniform.scene[40].opacity = 0.15;
    const Vec4d half = uniform.Run(1000.0f, false);
    CHECK(half.x > isolated.x && half.x < static_cast<double>(0.3f));
    uniform.scene[40].opacity = 1.0;
    // 이웃이 다른 profile(행 1, bleed 0.5)이면 표본 색이 bleed만큼 줄어 같은 profile 결과보다
    // 어둡다.
    for (int32 index = 0; index < UniformBurley::Side * UniformBurley::Side; ++index) {
        if (index != 40) {
            uniform.scene[index].profile = true;
            uniform.scene[index].profileEncoded = 1.0 / 255.0;
            uniform.setup[index] = Vec4d(0.3, 0.5, 0.7, 100.0);
            uniform.profileIds[index] = 1u;
        }
    }

    const Vec4d bled = uniform.Run(1000.0f, false);
    CHECK(bled.x < same.x && bled.x > 0.3 * 0.5);
    CHECK(uniform.Run(1000.0f, true).x == bled.x);
}

TEST(Renderer_SubsurfaceBurleyVarianceHistory) {
    // history 0, 가중 0.2: 잔차 = L(1^(1/2.2)) − L(0.25^(1/2.2)), a = 0.2 × 잔차, b = 0.16 × 잔차²,
    // g = 옛 b × N = 0(FullRes), r = 0.2 × 8 / 64다. OffScreen이면 가중 1, 표본 수 0이면 0이다.
    const Vec4d surface(1.0, 1.0, 1.0, 8.0);
    const Vec4d control(0.25, 0.25, 0.25, 100.0);
    const double residual = 1.0 - platform::PlatformMath::Pow(0.25, 1.0 / 2.2);
    const Vec4d updated =
        render::SubsurfaceBurleyVarianceHistory(surface, control, Vec4d(), false, false);
    CHECK(Near(updated.w, 0.2 * residual, 1.0e-5) &&
          Near(updated.z, 0.16 * residual * residual, 1.0e-5));
    CHECK(updated.y == 0.0 && Near(updated.x, 0.025, 1.0e-6));
    const Vec4d half = render::SubsurfaceBurleyVarianceHistory(
        surface, control, Vec4d(0.0, 10.0, 0.5, 0.0), false, true);
    CHECK(Near(half.y, 0.8 * 10.0 + 0.2 * 8.0, 1.0e-5));
    const Vec4d offScreen = render::SubsurfaceBurleyVarianceHistory(
        surface, control, Vec4d(0.0, 0.0, 0.5, 0.0), true, false);
    CHECK(Near(offScreen.w, residual, 1.0e-5) && offScreen.z == 0.0 &&
          Near(offScreen.y, 4.0, 1.0e-6));
    CHECK(render::SubsurfaceBurleyVarianceHistory(Vec4d(1.0, 1.0, 1.0, 0.0), control, Vec4d(),
                                                  false, false) == Vec4d());
}

// 재투영 시험 입력이다(RS9b4b 32.9.5절): 8×8 산란 = 장면, history texel 값 = x + 8y, 깊이 0.5, clip
// 열은 항등에서 시작한다.
constexpr int32 HistorySide = 8;
constexpr usize HistoryTexels = static_cast<usize>(HistorySide) * HistorySide;

struct HistoryFixture {
    Vec4d history[HistoryTexels];
    float deviceZ[HistoryTexels];
    Vec4d velocity[HistoryTexels];
    render::SubsurfaceBurleyHistoryInputs inputs;
    render::SubsurfaceViewport viewport;

    HistoryFixture() noexcept {
        for (usize index = 0; index < HistoryTexels; ++index) {
            history[index] = Vec4d(static_cast<double>(index), 0.0, 0.0, 0.0);
            deviceZ[index] = 0.5f;
            velocity[index] = Vec4d(65504.0, 0.0, 0.0, 0.0);
        }

        inputs.history.texels = Span<const Vec4d>(history, HistoryTexels);
        inputs.history.extent = IntVec2(HistorySide, HistorySide);
        inputs.deviceZ = Span<const float>(deviceZ, HistoryTexels);
        inputs.sceneExtent = IntVec2(HistorySide, HistorySide);
        inputs.prevClipX = Vec4(1.0f, 0.0f, 0.0f, 0.0f);
        inputs.prevClipY = Vec4(0.0f, 1.0f, 0.0f, 0.0f);
        inputs.prevClipW = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        viewport =
            render::ComputeSubsurfaceViewport(IntVec2(0, 0), IntVec2(HistorySide, HistorySide),
                                              IntVec2(HistorySide, HistorySide), false);
    }
};

TEST(Renderer_SubsurfaceBurleyHistoryReprojection) {
    HistoryFixture fixture;
    // 항등: 자기 texel(2, 5)이다 — history uv = 0.3125·0.6875(× 8 = 2.5·5.5).
    const render::SubsurfaceBurleyHistoryState still =
        render::SubsurfaceBurleyHistoryOf(fixture.inputs, fixture.viewport, IntVec2(2, 5));
    CHECK(!still.offScreen && still.historyTexel == IntVec2(2, 5) && still.history.x == 42.0);
    CHECK(!still.texelBoundary && !still.offScreenBoundary && !still.velocityUsed);
    // clip x 평행 이동 0.5: 과거 screen x = x + 0.5 — (1, 3)은 x −0.625 → −0.125(uv 0.4375, texel
    // 3), (6, 3)은 0.625 → 1.125로 OffScreen(history 0)이다.
    fixture.inputs.prevClipX = Vec4(1.0f, 0.0f, 0.0f, 0.5f);
    const render::SubsurfaceBurleyHistoryState moved =
        render::SubsurfaceBurleyHistoryOf(fixture.inputs, fixture.viewport, IntVec2(1, 3));
    CHECK(!moved.offScreen && moved.historyTexel == IntVec2(3, 3) && moved.history.x == 27.0);
    const render::SubsurfaceBurleyHistoryState away =
        render::SubsurfaceBurleyHistoryOf(fixture.inputs, fixture.viewport, IntVec2(6, 3));
    CHECK(away.offScreen && away.history == Vec4d() && away.historyTexel == IntVec2(-1, -1));
    // velocity: (2, 4)에 (이전 − 현재) uv (0.125, −0.03125)를 쓰면 카메라 이동 대신 그 값이다 —
    // 과거 uv (0.4375, 0.53125), texel (3, 4). 쓰지 않은 (5, 5)는 카메라 이동(x + 0.5 → uv
    // 0.9375)이다.
    fixture.velocity[4 * HistorySide + 2] = Vec4d(0.125, -0.03125, 0.0, 0.0);
    fixture.inputs.velocity = Span<const Vec4d>(fixture.velocity, HistoryTexels);
    const render::SubsurfaceBurleyHistoryState velocity =
        render::SubsurfaceBurleyHistoryOf(fixture.inputs, fixture.viewport, IntVec2(2, 4));
    CHECK(velocity.velocityUsed && velocity.historyTexel == IntVec2(3, 4) &&
          velocity.history.x == 35.0);
    const render::SubsurfaceBurleyHistoryState camera =
        render::SubsurfaceBurleyHistoryOf(fixture.inputs, fixture.viewport, IntVec2(5, 5));
    CHECK(!camera.velocityUsed && camera.historyTexel == IntVec2(7, 5) && !camera.offScreen);
    // history가 없으면 1×1 검정(texel (0, 0), 값 0)이다.
    fixture.inputs.history = render::SubsurfaceImage{};
    const render::SubsurfaceBurleyHistoryState none =
        render::SubsurfaceBurleyHistoryOf(fixture.inputs, fixture.viewport, IntVec2(5, 5));
    CHECK(!none.offScreen && none.historyTexel == IntVec2(0, 0) && none.history == Vec4d());
}

TEST(Renderer_SubsurfaceBurleySampleCountValue) {
    // FullRes 0.00325 ÷ 1e-4 = 32.5(자르면 32), HalfRes g 1·b 0.0005: E = 9, 45 − 9 = 36, 범위 밖은
    // [8, 64]로 자른다.
    CHECK(Near(render::SubsurfaceBurleySampleCountValue(Vec4d(0.0, 0.0, 0.00325, 0.0), false), 32.5,
               1.0e-5));
    CHECK(Near(render::SubsurfaceBurleySampleCountValue(Vec4d(0.0, 1.0, 0.0005, 0.0), true), 36.0,
               1.0e-5));
    CHECK(render::SubsurfaceBurleySampleCountValue(Vec4d(), false) == 8.0f);
    CHECK(render::SubsurfaceBurleySampleCountValue(Vec4d(0.0, 0.0, 1.0, 0.0), true) == 8.0f);
    CHECK(render::SubsurfaceBurleySampleCountValue(Vec4d(0.0, 0.0, 1.0, 0.0), false) == 64.0f);
}

} // namespace subsurface_burley_tests_file
