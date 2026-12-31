#include "TextureGraphToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <TextureGraphTools/TextureNodeOptions.h>

// 텍스처 그래프 노드 계산 시험이다(Docs/Design/TextureGraph.ko.md 5장).
namespace texture_graph_node_tests_file {

using namespace texture_graph_tools_test_env;

namespace {

constexpr uint32 NodeTestSize = 64;

float AverageRed(const TextureEvaluation& evaluation) noexcept {
    double sum = 0.0;
    for (const LinearColor& color : evaluation.image.Texels()) {
        sum += static_cast<double>(color.r);
    }

    return static_cast<float>(sum / static_cast<double>(evaluation.image.Texels().Size()));
}

// 두 색을 type 노드에 넣은 결과다.
LinearColor CombineColors(StringView type, StringView firstPin, StringView secondPin,
                          LinearColor first, LinearColor second) noexcept {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid node = document.Add(type);
    document.Connect(document.AddColor(first), "Output", node, firstPin);
    document.Connect(document.AddColor(second), "Output", node, secondPin);
    const TextureEvaluation evaluation(document, node, NodeTestSize, NodeTestSize);
    CHECK(document.ready && evaluation.IsOk());
    // 색 하나끼리의 계산은 화소를 늘리지 않는다.
    CHECK(evaluation.image.IsConstant());
    return evaluation.IsOk() ? evaluation.At(0, 0) : LinearColor();
}

// 양쪽 끝의 화소가 이웃한 화소만큼 비슷한지로 이음매가 없는지를 본다.
bool TilesWithoutSeam(const TextureEvaluation& evaluation) noexcept {
    const TextureImage& image = evaluation.image;
    float inside = 0.0f;
    float across = 0.0f;
    for (uint32 at = 0; at < image.Height(); ++at) {
        for (uint32 x = 1; x < image.Width(); ++x) {
            inside = math::Max(inside, math::Abs(image.At(x, at).r - image.At(x - 1, at).r));
        }

        across =
            math::Max(across, math::Abs(image.At(0, at).r - image.At(image.Width() - 1, at).r));
        across =
            math::Max(across, math::Abs(image.At(at, 0).r - image.At(at, image.Height() - 1).r));
    }

    return across <= inside * 1.5f;
}

} // namespace

TEST(TextureGraphNode_MathKeepsTheFirstAlpha) {
    const LinearColor a(0.5f, 0.25f, 1.0f, 0.5f);
    const LinearColor b(0.25f, 0.5f, 0.0f, 1.0f);
    CHECK(IsNear(CombineColors("Texture.Add", "A", "B", a, b), {0.75f, 0.75f, 1.0f, 0.5f}));
    CHECK(IsNear(CombineColors("Texture.Subtract", "A", "B", a, b), {0.25f, -0.25f, 1.0f, 0.5f}));
    CHECK(IsNear(CombineColors("Texture.Multiply", "A", "B", a, b), {0.125f, 0.125f, 0.0f, 0.5f}));
    CHECK(IsNear(CombineColors("Texture.Divide", "A", "B", a, b), {2.0f, 0.5f, 0.0f, 0.5f}));
    CHECK(IsNear(CombineColors("Texture.Minimum", "A", "B", a, b), {0.25f, 0.25f, 0.0f, 0.5f}));
    CHECK(IsNear(CombineColors("Texture.Maximum", "A", "B", a, b), {0.5f, 0.5f, 1.0f, 0.5f}));
    CHECK(IsNear(CombineColors("Texture.Power", "Base", "Exponent", a, {2.0f, 2.0f, 2.0f}),
                 {0.25f, 0.0625f, 1.0f, 0.5f}));
}

TEST(TextureGraphNode_BlendWeighsTheForegroundAlpha) {
    const LinearColor base(0.5f, 0.5f, 0.5f, 1.0f);
    CHECK(IsNear(
        CombineColors("Texture.Blend", "Background", "Foreground", base, {1.0f, 0.0f, 0.0f, 0.5f}),
        {0.75f, 0.25f, 0.25f, 1.0f}));
    // 투명한 배경은 전경이 덮은 만큼 불투명해진다.
    CHECK(IsNear(CombineColors("Texture.Blend", "Background", "Foreground",
                               {0.0f, 0.0f, 0.0f, 0.0f}, LinearColor::White()),
                 LinearColor::White()));
}

TEST(TextureGraphNode_AdjustmentsChangeTheColor) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid color = document.AddColor({0.25f, 0.5f, 0.75f, 0.5f});
    const auto evaluate = [&](Guid node) noexcept {
        document.Connect(color, "Output", node, "Image");
        const TextureEvaluation evaluation(document, node, NodeTestSize, NodeTestSize);
        CHECK(evaluation.IsOk());
        return evaluation.IsOk() ? evaluation.At(0, 0) : LinearColor();
    };
    CHECK(IsNear(evaluate(document.Add("Texture.Invert")), {0.75f, 0.5f, 0.25f, 0.5f}));

    const Guid contrast = document.Add("Texture.BrightnessContrast");
    CHECK(document.SetFloat(contrast, "Contrast", 2.0f));
    CHECK(document.SetFloat(contrast, "Brightness", 0.25f));
    CHECK(IsNear(evaluate(contrast), {0.25f, 0.75f, 1.25f, 0.5f}));

    const Guid levels = document.Add("Texture.Levels");
    CHECK(document.SetFloat(levels, "InBlack", 0.25f));
    CHECK(document.SetFloat(levels, "InWhite", 0.75f));
    CHECK(IsNear(evaluate(levels), {0.0f, 0.5f, 1.0f, 0.5f}));

    const Guid threshold = document.Add("Texture.Threshold");
    CHECK(document.SetFloat(threshold, "Threshold", 0.9f));
    CHECK(IsNear(evaluate(threshold), LinearColor::Black()));

    // 한 바퀴의 1/3을 돌리면 빨강이 초록이 된다.
    const Guid red = document.AddColor(LinearColor::Red());
    const Guid hue = document.Add("Texture.HueSaturation");
    CHECK(document.SetFloat(hue, "Hue", 120.0f));
    document.Connect(red, "Output", hue, "Image");
    const TextureEvaluation turned(document, hue, NodeTestSize, NodeTestSize);
    CHECK(turned.IsOk() && IsNear(turned.At(0, 0), LinearColor::Green()));
}

TEST(TextureGraphNode_ChannelsSplitAndCombine) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid color = document.AddColor({0.1f, 0.2f, 0.3f, 0.4f});
    const Guid split = document.Add("Texture.SplitChannels");
    document.Connect(color, "Output", split, "Image");
    const Guid combine = document.Add("Texture.CombineChannels");
    document.Connect(split, "A", combine, "R");
    document.Connect(split, "B", combine, "G");
    document.Connect(split, "G", combine, "B");
    const TextureEvaluation evaluation(document, combine, NodeTestSize, NodeTestSize);
    // 잇지 않은 알파는 불투명이다.
    CHECK(evaluation.IsOk() && IsNear(evaluation.At(0, 0), {0.4f, 0.3f, 0.2f, 1.0f}));
}

TEST(TextureGraphNode_NoiseTilesAndFollowsItsSeed) {
    TextureToolsEnv env;
    for (const TextureNoiseKind kind :
         {TextureNoiseKind::Perlin, TextureNoiseKind::Value, TextureNoiseKind::Worley}) {
        TextureDocument document(env);
        const Guid noise = document.Add("Texture.Noise");
        CHECK(document.SetInteger(noise, "Kind", static_cast<int64>(kind)));
        CHECK(document.SetInteger(noise, "Scale", 3));
        CHECK(document.SetInteger(noise, "Octaves", 2));
        const TextureEvaluation first(document, noise, NodeTestSize, NodeTestSize);
        const TextureEvaluation again(document, noise, NodeTestSize, NodeTestSize);
        CHECK(first.IsOk() && again.IsOk());
        CHECK(first.image.Texels()[100] == again.image.Texels()[100]);
        CHECK(TilesWithoutSeam(first));
        for (const LinearColor& color : first.image.Texels()) {
            CHECK(color.r >= 0.0f && color.r <= 1.0f && color.r == color.g);
        }

        const float average = AverageRed(first);
        CHECK(average > 0.2f && average < 0.8f);

        CHECK(document.SetInteger(noise, "Seed", 7));
        const TextureEvaluation other(document, noise, NodeTestSize, NodeTestSize);
        CHECK(other.IsOk() && !(first.image.Texels()[100] == other.image.Texels()[100]));
    }
}

TEST(TextureGraphNode_ShapesCoverTheirArea) {
    TextureToolsEnv env;
    struct Row {
        TextureShapeKind kind;
        // 그림에서 흰색이 덮는 넓이다.
        float area;
    };

    // 폭 0.5인 모양이다. 육각형은 반지름 0.25, 고리는 바깥 반지름 0.25와 안쪽 0.125다.
    const Row rows[] = {{TextureShapeKind::Circle, 0.1963f},
                        {TextureShapeKind::Rectangle, 0.25f},
                        {TextureShapeKind::Polygon, 0.1624f},
                        {TextureShapeKind::Ring, 0.1473f}};
    for (const Row& row : rows) {
        TextureDocument document(env);
        const Guid shape = document.Add("Texture.Shape");
        CHECK(document.SetInteger(shape, "Kind", static_cast<int64>(row.kind)));
        CHECK(document.SetColor(shape, "Size", {0.5f, 0.5f, 0.0f, 0.0f}));
        CHECK(document.SetFloat(shape, "Softness", 0.0f));
        CHECK(document.SetFloat(shape, "Thickness", 0.5f));
        const TextureEvaluation evaluation(document, shape, 128, 128);
        CHECK(evaluation.IsOk() && math::Abs(AverageRed(evaluation) - row.area) < 0.01f);
        CHECK(evaluation.At(0, 0).r == 0.0f);
    }
}

TEST(TextureGraphNode_PatternsRepeat) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid checker = document.Add("Texture.Checker");
    CHECK(document.SetInteger(checker, "Columns", 2) && document.SetInteger(checker, "Rows", 2));
    const TextureEvaluation board(document, checker, NodeTestSize, NodeTestSize);
    CHECK(board.IsOk() && board.At(0, 0).r == 0.0f && board.At(40, 0).r == 1.0f &&
          board.At(0, 40).r == 1.0f && board.At(40, 40).r == 0.0f);

    const Guid gradient = document.Add("Texture.Gradient");
    const TextureEvaluation ramp(document, gradient, NodeTestSize, NodeTestSize);
    CHECK(ramp.IsOk() && ramp.At(0, 5).r < 0.01f && ramp.At(63, 5).r > 0.99f);

    const Guid bricks = document.Add("Texture.Bricks");
    CHECK(document.SetInteger(bricks, "Columns", 2) && document.SetInteger(bricks, "Rows", 2));
    const TextureEvaluation mask(document, bricks, NodeTestSize, NodeTestSize, 0);
    const TextureEvaluation random(document, bricks, NodeTestSize, NodeTestSize, 1);
    CHECK(mask.IsOk() && random.IsOk());
    // 첫 줄 벽돌의 가운데는 희고 모서리는 줄눈이다.
    CHECK(mask.At(16, 16).r == 1.0f && mask.At(0, 0).r < 0.5f);
    // 벽돌 하나 안에서는 값이 같고 옆 벽돌은 다르다.
    CHECK(random.At(8, 8) == random.At(20, 20) && !(random.At(8, 8) == random.At(40, 8)));
}

TEST(TextureGraphNode_BlurKeepsTheAverageAndTheSeam) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid checker = document.Add("Texture.Checker");
    CHECK(document.SetInteger(checker, "Columns", 4) && document.SetInteger(checker, "Rows", 4));
    const Guid blur = document.Add("Texture.Blur");
    document.Connect(checker, "Output", blur, "Image");
    CHECK(document.SetFloat(blur, "Radius", 0.0f));
    const TextureEvaluation sharp(document, blur, NodeTestSize, NodeTestSize);
    CHECK(sharp.IsOk() && IsNear(sharp.At(0, 0), LinearColor::Black()) &&
          IsNear(sharp.At(16, 0), LinearColor::White()));

    document.Node(blur).inputDefaults.Clear();
    CHECK(document.SetFloat(blur, "Radius", 0.1f));
    const TextureEvaluation soft(document, blur, NodeTestSize, NodeTestSize);
    CHECK(soft.IsOk() && math::Abs(AverageRed(soft) - 0.5f) < 1.0e-4f);
    // 그림 끝도 반대쪽 끝과 섞인다.
    CHECK(soft.At(0, 0).r > 0.2f && soft.At(0, 0).r < 0.8f);
    CHECK(TilesWithoutSeam(soft));
}

TEST(TextureGraphNode_BlurLooksTheSameAtEverySize) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid shape = document.Add("Texture.Shape");
    const Guid blur = document.Add("Texture.Blur");
    document.Connect(shape, "Output", blur, "Image");
    CHECK(document.SetFloat(blur, "Radius", 0.1f));
    const TextureEvaluation small(document, blur, 64, 64);
    const TextureEvaluation large(document, blur, 256, 256);
    CHECK(small.IsOk() && large.IsOk());
    for (uint32 at = 0; at < 64; at += 4) {
        CHECK(math::Abs(small.At(at, 32).r - large.At(at * 4 + 2, 130).r) < 0.03f);
    }
}

TEST(TextureGraphNode_NormalsFollowTheSlope) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid shape = document.Add("Texture.Shape");
    CHECK(document.SetFloat(shape, "Softness", 0.25f));
    const Guid normal = document.Add("Texture.NormalFromHeight");
    document.Connect(shape, "Output", normal, "Height");
    const TextureEvaluation directX(document, normal, NodeTestSize, NodeTestSize);
    CHECK(directX.IsOk());
    // 볼록한 원이다. 오른쪽 비탈은 빨강이 크고, 아래쪽 비탈은 초록이 크다(DirectX).
    CHECK(directX.At(54, 32).r > 0.55f && directX.At(9, 32).r < 0.45f);
    CHECK(directX.At(32, 54).g > 0.55f && directX.At(32, 9).g < 0.45f);
    CHECK(directX.At(0, 0).b > 0.99f);

    CHECK(document.SetInteger(normal, "Format", static_cast<int64>(TextureNormalFormat::OpenGl)));
    const TextureEvaluation openGl(document, normal, NodeTestSize, NodeTestSize);
    CHECK(openGl.IsOk() && openGl.At(32, 54).g < 0.45f);
}

TEST(TextureGraphNode_WarpAndTransformMoveTheImage) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid gradient = document.Add("Texture.Gradient");
    const Guid warp = document.Add("Texture.Warp");
    document.Connect(gradient, "Output", warp, "Image");
    CHECK(document.SetColor(warp, "Offset", {1.0f, 0.5f, 0.0f, 1.0f}));
    CHECK(document.SetFloat(warp, "Intensity", 0.5f));
    const TextureEvaluation warped(document, warp, NodeTestSize, NodeTestSize);
    // 오른쪽으로 1/4 떨어진 곳을 읽는다.
    CHECK(warped.IsOk() && math::Abs(warped.At(16, 3).r - 0.5078f) < 1.0e-3f);

    const Guid transform = document.Add("Texture.Transform");
    document.Connect(gradient, "Output", transform, "Image");
    CHECK(document.SetFloat(transform, "Rotation", 90.0f));
    const TextureEvaluation turned(document, transform, NodeTestSize, NodeTestSize);
    // 가로 경사가 세로 경사가 된다.
    CHECK(turned.IsOk() && math::Abs(turned.At(5, 40).r - turned.At(50, 40).r) < 1.0e-3f);
    CHECK(math::Abs(turned.At(5, 40).r - turned.At(5, 20).r) > 0.25f);
}

TEST(TextureGraphNode_EdgesAreWhereTheImageChanges) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid checker = document.Add("Texture.Checker");
    CHECK(document.SetInteger(checker, "Columns", 2) && document.SetInteger(checker, "Rows", 2));
    const Guid edges = document.Add("Texture.EdgeDetect");
    document.Connect(checker, "Output", edges, "Image");
    const TextureEvaluation evaluation(document, edges, NodeTestSize, NodeTestSize);
    CHECK(evaluation.IsOk() && evaluation.At(16, 16).r == 0.0f && evaluation.At(32, 16).r > 0.5f);
}

} // namespace texture_graph_node_tests_file
