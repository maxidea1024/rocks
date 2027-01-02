#include "TextureGraphToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <Core/Math/Float16.h>
#include <Task/WorkerScheduler.h>
#include <TextureGraphTools/TextureOutputEncode.h>
#include <string.h>

// 텍스처 그래프 계산기 시험이다(Docs/Design/TextureGraph.ko.md 6장): 순서와 재경유, 문제 보고, 출력
// 설정, 텍스처 읽기, 원본 byte.
namespace texture_graph_evaluator_tests_file {

using namespace texture_graph_tools_test_env;

namespace {

constexpr uint32 EvaluationSize = 64;
constexpr Guid LoadedTextureId{0x5458415353455431ull, 9};

// 왼쪽 반이 빨강, 오른쪽 반이 파랑인 4x2 그림을 준다.
class HalvesLoader final : public TextureImageLoader {
public:
    Result<void> LoadTexture(AssetId texture, TextureImage& out) noexcept override {
        ++loads;
        if (!(texture == AssetId{LoadedTextureId})) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto sized = out.TryAllocate(4, 2); !sized) {
            return sized;
        }

        for (uint32 y = 0; y < 2; ++y) {
            for (uint32 x = 0; x < 4; ++x) {
                out.At(x, y) = x < 2 ? LinearColor::Red() : LinearColor::Blue();
            }
        }

        return Result<void>::Success();
    }

    uint32 loads = 0;
};

TextureGraphProblemKind CollectProblem(TextureDocument& document) noexcept {
    TextureGraphEvaluator evaluator(document.env.allocator, document.env.nodes);
    Array<TextureGraphOutput> outputs(document.env.allocator);
    TextureGraphProblem problem;
    CHECK(evaluator.Open(document.document, problem));
    CHECK(!evaluator.CollectOutputs(outputs, problem));
    return problem.kind;
}

} // namespace

TEST(TextureGraphEvaluator_FollowsReroutesAndSharedInputs) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid noise = document.Add("Texture.Noise");
    const Guid reroute = document.Add("Graph.Reroute");
    const Guid invert = document.Add("Texture.Invert");
    const Guid add = document.Add("Texture.Add");
    const Guid output = document.Add("Texture.Output");
    document.Connect(noise, "Output", reroute, "In");
    document.Connect(reroute, "Out", invert, "Image");
    document.Connect(reroute, "Out", add, "A");
    document.Connect(invert, "Output", add, "B");
    document.Connect(add, "Output", output, "Image");
    // 노이즈와 그 반전의 합은 어디서나 1이다.
    const TextureEvaluation evaluation(document, output, EvaluationSize, EvaluationSize);
    CHECK(evaluation.IsOk() && evaluation.image.Width() == EvaluationSize);
    CHECK(IsNear(evaluation.At(3, 5), LinearColor::White()) &&
          IsNear(evaluation.At(60, 41), LinearColor::White()));

    const TextureEvaluation passed(document, reroute, EvaluationSize, EvaluationSize);
    const TextureEvaluation source(document, noise, EvaluationSize, EvaluationSize);
    CHECK(passed.IsOk() && source.IsOk() && passed.At(9, 9) == source.At(9, 9));
}

TEST(TextureGraphEvaluator_OutputWithoutInputShowsItsColor) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid output = document.Add("Texture.Output");
    CHECK(document.SetColor(output, "Image", LinearColor::Green()));
    const TextureEvaluation evaluation(document, output, EvaluationSize, EvaluationSize);
    CHECK(evaluation.IsOk() && evaluation.At(0, 0) == LinearColor::Green());
}

TEST(TextureGraphEvaluator_ReportsTheNodeOfAProblem) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid first = document.Add("Texture.Invert");
    const Guid second = document.Add("Texture.Invert");
    document.Connect(first, "Output", second, "Image");
    document.Connect(second, "Output", first, "Image");
    const TextureEvaluation loop(document, first, EvaluationSize, EvaluationSize);
    CHECK(!loop.IsOk() && loop.problem.kind == TextureGraphProblemKind::Cycle);

    const Guid unknown = document.Add("Texture.DoesNotExist");
    const TextureEvaluation missing(document, unknown, EvaluationSize, EvaluationSize);
    CHECK(!missing.IsOk() && missing.problem.kind == TextureGraphProblemKind::UnknownNode &&
          missing.problem.node == unknown);

    const Guid noise = document.Add("Texture.Noise");
    const Guid blur = document.Add("Texture.Blur");
    document.Connect(noise, "Output", blur, "Image");
    document.Connect(noise, "Output", blur, "Radius");
    const TextureEvaluation wide(document, blur, EvaluationSize, EvaluationSize);
    CHECK(!wide.IsOk() && wide.problem.kind == TextureGraphProblemKind::NeedsSingleValue &&
          wide.problem.node == blur);
    const TextureEvaluation nothing(document, Guid{1, 2}, EvaluationSize, EvaluationSize);
    CHECK(!nothing.IsOk() && nothing.result.Error() == ErrorCode::NotFound);
}

// 접힌 노드의 출력을 자기 입력에 이으면 순환이다(안에서 계산하든 지나가기만 하든).
TEST(TextureGraphEvaluator_CollapsedNodeThatFeedsItselfIsACycle) {
    TextureToolsEnv env;
    for (const bool computes : {true, false}) {
        TextureDocument document(env);
        const Guid collapsed = document.Add(nodegraph::CollapsedNodeTypeName);
        const Guid shown = document.Add("Texture.Invert");
        document.Connect(collapsed, "o", collapsed, "a");
        document.Connect(collapsed, "o", shown, "Image");
        nodegraph::Graph sub(env.allocator);
        sub.id = Guid{TextureNodeIdHigh, 1000};
        sub.role = nodegraph::GraphRole::Collapsed;
        sub.ownerNode = collapsed;
        REQUIRE(document.document.graphs.TryPushBack(Move(sub)));
        document.target = 1;
        const Guid entry = document.Add(nodegraph::GraphInputNodeTypeName);
        const Guid exit = document.Add(nodegraph::GraphOutputNodeTypeName);
        if (computes) {
            const Guid invert = document.Add("Texture.Invert");
            document.Connect(entry, "a", invert, "Image");
            document.Connect(invert, "Output", exit, "o");
        } else {
            document.Connect(entry, "a", exit, "o");
        }

        REQUIRE(document.ready);
        const TextureEvaluation loop(document, shown, EvaluationSize, EvaluationSize);
        CHECK(!loop.IsOk() && loop.problem.kind == TextureGraphProblemKind::Cycle);
        CHECK(computes || loop.problem.node == collapsed);
    }
}

// 까닭마다 번역할 문구가 따로 있다. 까닭이 없으면 번역하지 않는 글이다.
TEST(TextureGraphProblem_EveryKindHasItsOwnText) {
    CHECK(TextureGraphProblemText(TextureGraphProblemKind::None).IsInvariant());
    constexpr uint8 Last = static_cast<uint8>(TextureGraphProblemKind::DuplicateOutputName);
    for (uint8 kind = 1; kind <= Last; ++kind) {
        const TextLiteral text =
            TextureGraphProblemText(static_cast<TextureGraphProblemKind>(kind));
        CHECK(!text.IsInvariant() && !text.Source().IsEmpty());
        for (uint8 other = 1; other < kind; ++other) {
            const TextLiteral before =
                TextureGraphProblemText(static_cast<TextureGraphProblemKind>(other));
            CHECK(before.Key() != text.Key() && before.Source() != text.Source());
        }
    }
}

TEST(TextureGraphEvaluator_CollectsOutputsAndRejectsBadNames) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid color = document.Add("Texture.Output");
    const Guid normal = document.Add("Texture.Output");
    CHECK(CollectProblem(document) == TextureGraphProblemKind::DuplicateOutputName);
    CHECK(document.SetText(normal, "Name", "../Normal"));
    CHECK(CollectProblem(document) == TextureGraphProblemKind::BadOutputName);
    document.Node(normal).inputDefaults.Clear();
    CHECK(document.SetText(normal, "Name", "Normal"));
    CHECK(document.SetInteger(normal, "Kind", static_cast<int64>(TextureOutputKind::NormalMap)));
    CHECK(document.SetInteger(normal, "Width", 256));

    TextureGraphEvaluator evaluator(env.allocator, env.nodes);
    Array<TextureGraphOutput> outputs(env.allocator);
    TextureGraphProblem problem;
    CHECK(evaluator.CollectOutputs(outputs, problem).Error() == ErrorCode::NotReady);
    CHECK(evaluator.Open(document.document, problem));
    CHECK(evaluator.CollectOutputs(outputs, problem) && outputs.Size() == 2);
    CHECK(outputs[0].node == color && outputs[0].name.View() == StringView("Output") &&
          outputs[0].kind == TextureOutputKind::Color &&
          outputs[0].width == DefaultTextureOutputSize);
    CHECK(outputs[1].node == normal && outputs[1].kind == TextureOutputKind::NormalMap &&
          outputs[1].width == 256 && outputs[1].height == DefaultTextureOutputSize);
}

TEST(TextureGraphEvaluator_ReadsTexturesThroughTheLoader) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid texture = document.Add("Texture.Texture");
    HalvesLoader loader;
    // 고르지 않은 텍스처는 검정이고 읽지 않는다.
    const TextureEvaluation empty(document, texture, EvaluationSize, EvaluationSize, 0, &loader);
    CHECK(empty.IsOk() && empty.At(0, 0) == LinearColor::Black() && loader.loads == 0);

    nodegraph::GraphPinValue value;
    value.asset = LoadedTextureId;
    CHECK(document.Set(texture, "Texture", value));
    const TextureEvaluation grown(document, texture, EvaluationSize, EvaluationSize, 0, &loader);
    CHECK(grown.IsOk() && IsNear(grown.At(16, 20), LinearColor::Red()) &&
          IsNear(grown.At(48, 20), LinearColor::Blue()));
    const TextureEvaluation shrunk(document, texture, 1, 1, 0, &loader);
    CHECK(shrunk.IsOk() && IsNear(shrunk.At(0, 0), {0.5f, 0.0f, 0.5f, 1.0f}));
    const TextureEvaluation unread(document, texture, EvaluationSize, EvaluationSize);
    CHECK(!unread.IsOk() && unread.problem.kind == TextureGraphProblemKind::TextureNotLoaded);
}

TEST(TextureGraphEvaluator_SignsWhatDecidesTheImage) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid noise = document.Add("Texture.Noise");
    const Guid blur = document.Add("Texture.Blur");
    const Guid other = document.Add("Texture.Checker");
    document.Connect(noise, "Output", blur, "Image");
    const auto sign = [&](Guid node) noexcept {
        TextureGraphEvaluator evaluator(env.allocator, env.nodes);
        TextureGraphProblem problem;
        uint64 signature = 0;
        CHECK(evaluator.Open(document.document, problem));
        CHECK(evaluator.Sign(node, signature, problem));
        return signature;
    };
    const uint64 noiseBefore = sign(noise);
    const uint64 blurBefore = sign(blur);
    const uint64 otherBefore = sign(other);
    CHECK(sign(blur) == blurBefore && noiseBefore != blurBefore);
    // 앞 노드의 값은 뒤 노드에만 닿는다.
    CHECK(document.SetInteger(noise, "Seed", 3));
    CHECK(sign(noise) != noiseBefore && sign(blur) != blurBefore && sign(other) == otherBefore);
    document.Node(noise).inputDefaults.Clear();
    CHECK(sign(blur) == blurBefore);
    document.Connect(other, "Output", blur, "Radius");
    CHECK(sign(blur) != blurBefore);
}

TEST(TextureGraphEvaluator_WorkersGiveTheSameImage) {
    TextureToolsEnv env;
    WorkerScheduler scheduler(env.allocator);
    CHECK(scheduler.Start());
    TextureDocument document(env);
    const Guid noise = document.Add("Texture.Noise");
    const Guid blur = document.Add("Texture.Blur");
    document.Connect(noise, "Output", blur, "Image");
    const TextureEvaluation alone(document, blur, 128, 96);
    const TextureEvaluation shared(document, blur, 128, 96, 0, nullptr, &scheduler);
    CHECK(alone.IsOk() && shared.IsOk());
    CHECK(memcmp(alone.image.Texels().Data(), shared.image.Texels().Data(),
                 alone.image.Texels().Size() * sizeof(LinearColor)) == 0);
    CHECK(scheduler.Shutdown());
}

TEST(TextureOutputEncode_WritesTheSourceFormatOfEachKind) {
    SystemAllocator allocator;
    TextureImage image(allocator);
    CHECK(image.TryAllocate(2, 1));
    image.At(0, 0) = LinearColor(0.5f, 2.0f, -1.0f, 1.0f);
    image.At(1, 0) = LinearColor(1.0f, 0.0f, 0.0f, 0.0f);
    Array<uint8> bytes(allocator);
    const TextureOutputFormat color = TextureOutputFormatOf(TextureOutputKind::Color);
    CHECK(color.srgb && EncodeTextureOutput(image, 2, 1, color, bytes) && bytes.Size() == 8);
    // 선형 0.5는 sRGB 188이다.
    CHECK(bytes[0] == 188 && bytes[1] == 255 && bytes[2] == 0 && bytes[3] == 255 && bytes[7] == 0);

    const TextureOutputFormat mask = TextureOutputFormatOf(TextureOutputKind::Mask);
    CHECK(!mask.srgb && EncodeTextureOutput(image, 2, 1, mask, bytes) && bytes[0] == 128);
    const TextureOutputFormat gray = TextureOutputFormatOf(TextureOutputKind::Grayscale);
    CHECK(gray.source == TextureSourceFormat::G8 && EncodeTextureOutput(image, 2, 1, gray, bytes));
    CHECK(bytes.Size() == 2 && bytes[0] == 128 && bytes[1] == 255);

    // HDR은 1보다 큰 값과 음수를 지킨다.
    const TextureOutputFormat hdr = TextureOutputFormatOf(TextureOutputKind::Hdr);
    CHECK(EncodeTextureOutput(image, 2, 1, hdr, bytes) && bytes.Size() == 16);
    uint16 green = 0;
    memcpy(&green, bytes.Data() + sizeof(uint16), sizeof(green));
    CHECK(Float16::FromBits(green).ToFloat() == 2.0f);

    CHECK(EncodeTextureOutput(image, 4, 4, color, bytes).Error() == ErrorCode::InvalidArgument);
    CHECK(image.TrySetConstant(LinearColor::White()));
    CHECK(EncodeTextureOutput(image, 4, 4, color, bytes) && bytes.Size() == 64);
}

} // namespace texture_graph_evaluator_tests_file
