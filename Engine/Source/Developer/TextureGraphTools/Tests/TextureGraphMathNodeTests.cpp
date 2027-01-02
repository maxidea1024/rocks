#include "TextureGraphToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <TextureGraphTools/TextureNodeOptions.h>

// 수식 노드의 계산 시험이다(Docs/Design/TextureGraph.ko.md 5.3절). 색 하나를 넣어 손으로 구한 값과
// 견준다.
namespace texture_graph_math_node_tests_file {

using namespace texture_graph_tools_test_env;

namespace {

constexpr uint32 MathTestSize = 32;
constexpr float MathTolerance = 1.0e-4f;

// type 노드 하나에 색과 값을 넣고 계산한다.
struct MathNode {
    explicit MathNode(StringView type) noexcept : document(env), node(document.Add(type)) {
    }

    MathNode& Color(StringView pin, LinearColor color) noexcept {
        document.Connect(document.AddColor(color), "Output", node, pin);
        return *this;
    }

    MathNode& Number(StringView pin, float value) noexcept {
        document.ready = document.SetFloat(node, pin, value) && document.ready;
        return *this;
    }

    MathNode& Choice(StringView pin, int64 value) noexcept {
        document.ready = document.SetInteger(node, pin, value) && document.ready;
        return *this;
    }

    bool Is(const LinearColor& expected) noexcept {
        const TextureEvaluation evaluation(document, node, MathTestSize, MathTestSize);
        return document.ready && evaluation.IsOk() &&
               IsNear(evaluation.At(0, 0), expected, MathTolerance);
    }

    TextureToolsEnv env;
    TextureDocument document;
    Guid node;
};

LinearColor Gray(float value) noexcept {
    return {value, value, value, 1.0f};
}

} // namespace

TEST(TextureGraphNode_ProductsCombineTheChannels) {
    const LinearColor a(0.5f, 0.25f, 1.0f, 0.4f);
    const LinearColor b(0.2f, 0.4f, 0.1f, 1.0f);
    CHECK(MathNode("Texture.MultiplyAdd")
              .Color("A", a)
              .Color("B", b)
              .Color("C", {0.1f, 0.2f, 0.3f, 1.0f})
              .Is({0.2f, 0.3f, 0.4f, 0.4f}));
    // 0.1 + 0.1 + 0.1이다.
    CHECK(MathNode("Texture.Dot").Color("A", a).Color("B", b).Is(Gray(0.3f)));
    CHECK(MathNode("Texture.Cross")
              .Color("A", {1.0f, 0.0f, 0.0f, 1.0f})
              .Color("B", {0.0f, 1.0f, 0.0f, 1.0f})
              .Is({0.0f, 0.0f, 1.0f, 1.0f}));
    CHECK(MathNode("Texture.Lerp")
              .Color("A", Gray(0.2f))
              .Color("B", Gray(0.6f))
              .Color("Alpha", Gray(0.25f))
              .Is(Gray(0.3f)));
}

TEST(TextureGraphNode_FunctionsApplyToEveryChannel) {
    struct Case {
        StringView type;
        LinearColor in;
        LinearColor out;
    };

    const Case cases[] = {
        {"Texture.Absolute", {-0.5f, 0.25f, -2.0f, 0.5f}, {0.5f, 0.25f, 2.0f, 0.5f}},
        {"Texture.Ceil", {0.1f, 1.0f, -0.5f, 0.5f}, {1.0f, 1.0f, 0.0f, 0.5f}},
        {"Texture.Floor", {0.9f, 1.0f, -0.5f, 0.5f}, {0.0f, 1.0f, -1.0f, 0.5f}},
        {"Texture.Round", {0.4f, 0.5f, 1.6f, 0.5f}, {0.0f, 1.0f, 2.0f, 0.5f}},
        {"Texture.Square", {0.5f, -2.0f, 3.0f, 0.5f}, {0.25f, 4.0f, 9.0f, 0.5f}},
        {"Texture.Cube", {0.5f, -2.0f, 1.0f, 0.5f}, {0.125f, -8.0f, 1.0f, 0.5f}},
        // 음수의 제곱근은 0이고, 세제곱근은 부호를 지킨다.
        {"Texture.SquareRoot", {0.25f, -1.0f, 4.0f, 0.5f}, {0.5f, 0.0f, 2.0f, 0.5f}},
        {"Texture.CubeRoot", {0.125f, -8.0f, 1.0f, 0.5f}, {0.5f, -2.0f, 1.0f, 0.5f}},
        {"Texture.Exponential", {0.0f, 1.0f, -1.0f, 0.5f}, {1.0f, 2.71828f, 0.367879f, 0.5f}},
        {"Texture.Logarithm", {1.0f, 2.71828f, 0.367879f, 0.5f}, {0.0f, 1.0f, -1.0f, 0.5f}},
        {"Texture.Logarithm2", {1.0f, 8.0f, 0.5f, 0.5f}, {0.0f, 3.0f, -1.0f, 0.5f}},
        {"Texture.Logarithm10", {1.0f, 100.0f, 0.1f, 0.5f}, {0.0f, 2.0f, -1.0f, 0.5f}},
        {"Texture.RgbToHsv", {0.0f, 1.0f, 0.0f, 0.5f}, {0.333333f, 1.0f, 1.0f, 0.5f}},
        {"Texture.HsvToRgb", {0.666667f, 1.0f, 0.5f, 0.5f}, {0.0f, 0.0f, 0.5f, 0.5f}}};
    for (const Case& each : cases) {
        CHECK(MathNode(each.type).Color("Image", each.in).Is(each.out));
    }

    CHECK(MathNode("Texture.Grayscale")
              .Color("Image", {0.0f, 1.0f, 0.0f, 1.0f})
              .Is(Gray(LinearColor(0.0f, 1.0f, 0.0f, 1.0f).Luminance())));
}

TEST(TextureGraphNode_RangesAndTrigonometry) {
    const LinearColor image(-1.0f, 0.5f, 2.0f, 1.0f);
    CHECK(MathNode("Texture.Clamp").Color("Image", image).Is({0.0f, 0.5f, 1.0f, 1.0f}));
    // 거꾸로 적은 범위는 Min이다.
    CHECK(MathNode("Texture.Clamp")
              .Color("Image", image)
              .Number("Min", 0.75f)
              .Number("Max", 0.25f)
              .Is(Gray(0.75f)));
    CHECK(MathNode("Texture.SmoothStep")
              .Color("Image", {0.2f, 0.4f, 0.6f, 1.0f})
              .Number("Min", 0.2f)
              .Number("Max", 0.6f)
              .Is({0.0f, 0.5f, 1.0f, 1.0f}));

    const auto trigonometry = [](TextureTrigonometryKind kind, LinearColor in,
                                 LinearColor out) noexcept {
        return MathNode("Texture.Trigonometry")
            .Color("Image", in)
            .Choice("Function", static_cast<int64>(kind))
            .Is(out);
    };
    constexpr float HalfPi = math::Pi<float> * 0.5f;
    CHECK(trigonometry(TextureTrigonometryKind::Sine, {0.0f, HalfPi, -HalfPi, 1.0f},
                       {0.0f, 1.0f, -1.0f, 1.0f}));
    CHECK(trigonometry(TextureTrigonometryKind::Cosine, {0.0f, HalfPi, math::Pi<float>, 1.0f},
                       {1.0f, 0.0f, -1.0f, 1.0f}));
    CHECK(trigonometry(TextureTrigonometryKind::ArcTangent, {0.0f, 1.0f, -1.0f, 1.0f},
                       {0.0f, HalfPi * 0.5f, HalfPi * -0.5f, 1.0f}));
}

TEST(TextureGraphNode_IfThenElseComparesEveryPixel) {
    const LinearColor a(0.2f, 0.5f, 0.8f, 1.0f);
    const LinearColor yes(0.9f, 0.9f, 0.9f, 0.7f);
    const auto compare = [&](TextureCompareKind kind, TextureCompareChannels channels,
                             LinearColor expected) noexcept {
        return MathNode("Texture.IfThenElse")
            .Color("A", a)
            .Color("B", Gray(0.5f))
            .Color("Then", yes)
            .Color("Else", Gray(0.1f))
            .Choice("Operator", static_cast<int64>(kind))
            .Choice("Compare", static_cast<int64>(channels))
            .Is(expected);
    };
    constexpr auto Each = TextureCompareChannels::PerChannel;
    CHECK(compare(TextureCompareKind::Greater, Each, {0.1f, 0.1f, 0.9f, 0.7f}));
    CHECK(compare(TextureCompareKind::GreaterOrEqual, Each, {0.1f, 0.9f, 0.9f, 0.7f}));
    CHECK(compare(TextureCompareKind::Less, Each, {0.9f, 0.1f, 0.1f, 0.7f}));
    CHECK(compare(TextureCompareKind::Equal, Each, {0.1f, 0.9f, 0.1f, 0.7f}));
    CHECK(compare(TextureCompareKind::NotEqual, Each, {0.9f, 0.1f, 0.9f, 0.7f}));
    // 밝기로 견주면 색 전체가 한쪽이다. a의 밝기는 0.5보다 작다.
    CHECK(compare(TextureCompareKind::Less, TextureCompareChannels::Luminance, yes));
}

TEST(TextureGraphNode_MaterialIdPicksTheChosenColors) {
    const auto mask = [](LinearColor color, int64 count) noexcept {
        MathNode node("Texture.MaterialId");
        return node.Color("Image", color).Choice("Count", count).Is(Gray(1.0f));
    };
    // 기본 색은 빨강, 초록, 파랑, 노랑이다. Count만큼만 본다.
    CHECK(mask({1.0f, 0.0f, 0.0f, 1.0f}, 1) && mask({0.98f, 0.02f, 0.0f, 1.0f}, 1));
    CHECK(!mask({0.8f, 0.0f, 0.0f, 1.0f}, 4));
    CHECK(!mask({0.0f, 1.0f, 0.0f, 1.0f}, 1) && mask({0.0f, 1.0f, 0.0f, 1.0f}, 2));
    CHECK(!mask({1.0f, 1.0f, 0.0f, 1.0f}, 3) && mask({1.0f, 1.0f, 0.0f, 1.0f}, 4));
}

TEST(TextureGraphNode_ValuesBecomeColors) {
    CHECK(MathNode("Texture.Vector")
              .Number("X", 0.1f)
              .Number("Y", 0.2f)
              .Number("Z", 0.3f)
              .Number("W", 0.4f)
              .Is({0.1f, 0.2f, 0.3f, 0.4f}));
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid input = document.Add("Texture.InputColor");
    CHECK(document.SetColor(input, "Default", {0.2f, 0.4f, 0.6f, 1.0f}));
    const TextureEvaluation evaluation(document, input, MathTestSize, MathTestSize);
    CHECK(evaluation.IsOk() && IsNear(evaluation.At(0, 0), {0.2f, 0.4f, 0.6f, 1.0f}));
}

// 선을 따라 번지는 흐림은 그 방향만 흐리고, 방사형은 가운데를 그대로 둔다.
TEST(TextureGraphNode_LineBlursKeepTheOtherDirection) {
    constexpr uint32 Size = 64;
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid checker = document.Add("Texture.Checker");
    CHECK(document.SetInteger(checker, "Columns", 1) && document.SetInteger(checker, "Rows", 2));
    const Guid blur = document.Add("Texture.Blur");
    CHECK(document.SetInteger(blur, "Kind", static_cast<int64>(TextureBlurKind::Directional)) &&
          document.SetFloat(blur, "Radius", 0.1f));
    document.Connect(checker, "Output", blur, "Image");
    const TextureEvaluation source(document, checker, Size, Size);
    const TextureEvaluation along(document, blur, Size, Size);
    REQUIRE(document.ready && source.IsOk() && along.IsOk());
    // 가로 줄무늬를 가로로 흐리면 그대로다.
    CHECK(IsNear(along.At(5, 20), source.At(5, 20), MathTolerance));
    CHECK(IsNear(along.At(5, 31), source.At(5, 31), MathTolerance));

    CHECK(document.SetFloat(blur, "Angle", 90.0f));
    const TextureEvaluation across(document, blur, Size, Size);
    CHECK(across.IsOk() && math::Abs(across.At(5, 31).r - 0.5f) < 0.1f);
}

} // namespace texture_graph_math_node_tests_file
