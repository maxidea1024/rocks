#include "TextureGraphToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <TextureGraphTools/TextureNodeOptions.h>

// 타일, 칸, 표면, 비틀기 노드의 계산 시험이다(Docs/Design/TextureGraph.ko.md 5장).
namespace texture_graph_surface_node_tests_file {

using namespace texture_graph_tools_test_env;

namespace {

constexpr uint32 SurfaceTestSize = 64;

// 가운데에 흰 원이 있는 그림이다. softness가 크면 완만한 언덕이다.
Guid AddDot(TextureDocument& document, float size, float softness) noexcept {
    const Guid shape = document.Add("Texture.Shape");
    CHECK(document.SetColor(shape, "Size", {size, size, 0.0f, 0.0f}));
    CHECK(document.SetFloat(shape, "Softness", softness));
    return shape;
}

} // namespace

TEST(TextureGraphNode_TileSamplerRepeatsThePattern) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid tiles = document.Add("Texture.TileSampler");
    CHECK(document.SetInteger(tiles, "Columns", 4) && document.SetInteger(tiles, "Rows", 4));
    CHECK(document.SetFloat(tiles, "Scale", 0.5f));
    const TextureEvaluation plain(document, tiles, SurfaceTestSize, SurfaceTestSize);
    const TextureEvaluation random(document, tiles, SurfaceTestSize, SurfaceTestSize, 1);
    CHECK(plain.IsOk() && random.IsOk());
    // 칸(16화소)의 가운데 반만 흰색이다.
    CHECK(plain.At(8, 8).r == 1.0f && plain.At(1, 1).r == 0.0f && plain.At(56, 24).r == 1.0f);
    CHECK(random.At(8, 8) == random.At(6, 10) && !(random.At(8, 8) == random.At(24, 8)));

    // 흩은 타일도 끝에서 이어진다. 옆 칸으로 넘어간 타일이 잘리면 왼쪽 끝과 오른쪽 끝이 어긋난다.
    TextureDocument scattered(env);
    const Guid dots = AddDot(scattered, 0.5f, 0.5f);
    const Guid sampler = scattered.Add("Texture.TileSampler");
    scattered.Connect(dots, "Output", sampler, "Pattern");
    CHECK(scattered.SetInteger(sampler, "Columns", 3) && scattered.SetInteger(sampler, "Rows", 3));
    CHECK(scattered.SetFloat(sampler, "Scale", 1.5f));
    CHECK(scattered.SetFloat(sampler, "OffsetRandom", 1.0f));
    CHECK(scattered.SetFloat(sampler, "RotationRandom", 1.0f));
    const TextureEvaluation wide(scattered, sampler, 128, 128);
    CHECK(wide.IsOk());
    for (uint32 at = 0; at < 128; ++at) {
        CHECK(math::Abs(wide.At(0, at).r - wide.At(127, at).r) < 0.1f);
        CHECK(math::Abs(wide.At(at, 0).r - wide.At(at, 127).r) < 0.1f);
    }
}

TEST(TextureGraphNode_CellsMeetAtTheirBorders) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid cells = document.Add("Texture.Cells");
    CHECK(document.SetInteger(cells, "Scale", 4) && document.SetFloat(cells, "Jitter", 0.0f));
    const TextureEvaluation distance(document, cells, SurfaceTestSize, SurfaceTestSize, 0);
    const TextureEvaluation edge(document, cells, SurfaceTestSize, SurfaceTestSize, 1);
    const TextureEvaluation random(document, cells, SurfaceTestSize, SurfaceTestSize, 2);
    CHECK(distance.IsOk() && edge.IsOk() && random.IsOk());
    // 흩지 않은 칸은 폭 16화소의 정사각형이다.
    CHECK(distance.At(8, 8).r < 0.1f && distance.At(0, 0).r > 0.6f);
    CHECK(edge.At(8, 8).r > 0.9f && edge.At(0, 8).r < 0.1f);
    CHECK(random.At(2, 2) == random.At(13, 13) && !(random.At(8, 8) == random.At(24, 8)));
}

TEST(TextureGraphNode_ToneNodesMoveTheRange) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid ramp = document.Add("Texture.Gradient");
    const auto evaluate = [&](Guid node) noexcept {
        document.Connect(ramp, "Output", node, "Image");
        return TextureEvaluation(document, node, SurfaceTestSize, SurfaceTestSize);
    };
    const Guid scan = document.Add("Texture.HistogramScan");
    CHECK(document.SetFloat(scan, "Position", 0.25f) && document.SetFloat(scan, "Contrast", 1.0f));
    const TextureEvaluation scanned = evaluate(scan);
    CHECK(scanned.IsOk() && scanned.At(40, 0).r == 0.0f && scanned.At(52, 0).r == 1.0f);

    const Guid map = document.Add("Texture.GradientMap");
    CHECK(document.SetColor(map, "ColorA", LinearColor::Red()));
    CHECK(document.SetColor(map, "ColorD", LinearColor::Blue()));
    const TextureEvaluation mapped = evaluate(map);
    CHECK(mapped.IsOk() && IsNear(mapped.At(0, 0), LinearColor::Red(), 0.05f) &&
          IsNear(mapped.At(63, 0), LinearColor::Blue(), 0.05f));

    const Guid posterize = document.Add("Texture.Posterize");
    CHECK(document.SetInteger(posterize, "Levels", 2));
    const TextureEvaluation steps = evaluate(posterize);
    CHECK(steps.IsOk() && steps.At(31, 0).r == 0.0f && steps.At(32, 0).r == 1.0f);

    // 0.25에서 0.5까지만 쓰는 그림을 0에서 1로 늘린다.
    const Guid squeeze = document.Add("Texture.Levels");
    document.Connect(ramp, "Output", squeeze, "Image");
    CHECK(document.SetFloat(squeeze, "OutBlack", 0.25f));
    CHECK(document.SetFloat(squeeze, "OutWhite", 0.5f));
    const Guid stretch = document.Add("Texture.AutoLevels");
    document.Connect(squeeze, "Output", stretch, "Image");
    const TextureEvaluation levels(document, stretch, SurfaceTestSize, SurfaceTestSize);
    CHECK(levels.IsOk() && levels.At(0, 0).r < 1.0e-4f && levels.At(63, 0).r > 0.9999f);
}

TEST(TextureGraphNode_NormalBlendKeepsFlatDetailNeutral) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const LinearColor slanted(0.8f, 0.5f, 0.9f, 1.0f);
    const Guid base = document.AddColor(slanted);
    const Guid blend = document.Add("Texture.NormalBlend");
    document.Connect(base, "Output", blend, "Base");
    const TextureEvaluation flat(document, blend, SurfaceTestSize, SurfaceTestSize);
    CHECK(flat.IsOk() && IsNear(flat.At(0, 0), slanted, 1.0e-4f));

    // 반대로 기운 세부 노멀은 기울기를 지운다.
    document.Connect(document.AddColor({0.2f, 0.5f, 0.9f, 1.0f}), "Output", blend, "Detail");
    const TextureEvaluation cancelled(document, blend, SurfaceTestSize, SurfaceTestSize);
    CHECK(cancelled.IsOk() && IsNear(cancelled.At(0, 0), {0.5f, 0.5f, 1.0f, 1.0f}, 1.0e-4f));
}

TEST(TextureGraphNode_OcclusionAndCurvatureReadTheHeight) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid dot = AddDot(document, 0.5f, 0.05f);
    const Guid occlusion = document.Add("Texture.AmbientOcclusion");
    document.Connect(dot, "Output", occlusion, "Height");
    const TextureEvaluation hidden(document, occlusion, SurfaceTestSize, SurfaceTestSize);
    // 솟은 면의 가운데와 먼 바닥은 열려 있고 둘레의 바닥은 가려진다.
    CHECK(hidden.IsOk() && hidden.At(32, 32).r > 0.99f && hidden.At(1, 1).r > 0.99f &&
          hidden.At(13, 32).r < 0.9f);

    const Guid curvature = document.Add("Texture.Curvature");
    document.Connect(dot, "Output", curvature, "Height");
    CHECK(document.SetFloat(curvature, "Width", 0.02f));
    const TextureEvaluation curved(document, curvature, SurfaceTestSize, SurfaceTestSize);
    CHECK(curved.IsOk() && curved.At(32, 32).r == 0.5f && curved.At(17, 32).r > 0.55f &&
          curved.At(14, 32).r < 0.45f);
}

TEST(TextureGraphNode_DistanceFadesAroundTheMaskAndWraps) {
    TextureToolsEnv env;
    TextureDocument document(env);
    // 왼쪽 끝에 걸친 원이다. 오른쪽 끝에서도 가까워야 한다.
    const Guid dot = AddDot(document, 0.25f, 0.0f);
    CHECK(document.SetColor(dot, "Center", {0.125f, 0.5f, 0.0f, 0.0f}));
    const Guid distance = document.Add("Texture.Distance");
    document.Connect(dot, "Output", distance, "Mask");
    CHECK(document.SetFloat(distance, "Distance", 0.25f));
    const TextureEvaluation faded(document, distance, SurfaceTestSize, SurfaceTestSize);
    CHECK(faded.IsOk() && faded.At(8, 32).r == 1.0f);
    // 원의 오른쪽 끝(15화소)에서 8화소 떨어진 곳은 반이다.
    CHECK(math::Abs(faded.At(23, 32).r - 0.5f) < 0.05f);
    CHECK(math::Abs(faded.At(56, 32).r - 0.5f) < 0.05f);
    CHECK(faded.At(36, 32).r == 0.0f);

    const Guid nothing = document.Add("Texture.Distance");
    document.Connect(document.Add("Texture.Gradient"), "Output", nothing, "Mask");
    document.Connect(document.AddColor(LinearColor::White()), "Output", nothing, "Threshold");
    const TextureEvaluation black(document, nothing, SurfaceTestSize, SurfaceTestSize);
    CHECK(black.IsOk() && black.At(10, 10).r == 0.0f);
}

TEST(TextureGraphNode_DistortNodesMoveWhereTheyRead) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid ramp = document.Add("Texture.Gradient");
    const auto evaluate = [&](Guid node) noexcept {
        document.Connect(ramp, "Output", node, "Image");
        return TextureEvaluation(document, node, SurfaceTestSize, SurfaceTestSize);
    };
    const TextureEvaluation source(document, ramp, SurfaceTestSize, SurfaceTestSize);

    const Guid mirror = document.Add("Texture.Mirror");
    const TextureEvaluation mirrored = evaluate(mirror);
    CHECK(mirrored.IsOk() && mirrored.At(10, 3) == source.At(10, 3) &&
          mirrored.At(53, 3) == source.At(10, 3));

    const Guid warp = document.Add("Texture.DirectionalWarp");
    CHECK(document.SetFloat(warp, "Intensity", 0.25f));
    const TextureEvaluation warped = evaluate(warp);
    CHECK(warped.IsOk() && IsNear(warped.At(32, 3), source.At(16, 3)));

    const Guid swirl = document.Add("Texture.Swirl");
    CHECK(document.SetFloat(swirl, "Radius", 0.25f));
    const TextureEvaluation swirled = evaluate(swirl);
    // 반지름 밖은 그대로다.
    CHECK(swirled.IsOk() && IsNear(swirled.At(2, 2), source.At(2, 2)));
    CHECK(math::Abs(swirled.At(36, 32).r - source.At(36, 32).r) > 0.03f);

    // 경사의 끝은 0과 1이라 이음매가 있다.
    const TextureEvaluation seamless = evaluate(document.Add("Texture.MakeSeamless"));
    CHECK(seamless.IsOk() && math::Abs(seamless.At(0, 20).r - seamless.At(63, 20).r) < 0.05f);
    CHECK(IsNear(seamless.At(32, 32), source.At(32, 32)));

    // 평평한 경사면은 그림을 옮기지 않고, 언덕은 옮긴다.
    const Guid slope = document.Add("Texture.SlopeBlur");
    CHECK(document.SetFloat(slope, "Intensity", 0.1f));
    const TextureEvaluation still = evaluate(slope);
    CHECK(still.IsOk() && IsNear(still.At(20, 20), source.At(20, 20)));
    document.Connect(AddDot(document, 0.5f, 0.5f), "Output", slope, "Slope");
    const TextureEvaluation smeared(document, slope, SurfaceTestSize, SurfaceTestSize);
    CHECK(smeared.IsOk() && math::Abs(smeared.At(20, 32).r - source.At(20, 32).r) > 0.02f);
}

} // namespace texture_graph_surface_node_tests_file
