#include "TextureGraphToolsTestEnv.h"

#include <NodeGraph/GraphCommand.h>
#include <TextureGraphTools/TextureGraphCall.h>

// 다른 그래프를 부르는 노드와 함께 쓰는 출력 설정의 시험이다(Docs/Design/TextureGraph.ko.md 5.7절).
namespace texture_graph_call_tests_file {

using namespace texture_graph_tools_test_env;

namespace {

constexpr uint32 CallSize = 32;
constexpr AssetId CalledAsset{Guid{0x5458435241504831ull, 1}};
constexpr AssetId SecondAsset{Guid{0x5458435241504831ull, 2}};

// 정한 문서를 주는 loader다.
class GraphLoader final : public TextureImageLoader {
public:
    Result<void> LoadTexture(AssetId /*texture*/, TextureImage& /*out*/) noexcept override {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<const nodegraph::GraphDocument*> LoadGraph(AssetId graph) noexcept override {
        using Loaded = Result<const nodegraph::GraphDocument*>;
        if (graph == CalledAsset && called != nullptr) {
            return Loaded::Success(called);
        }

        if (graph == SecondAsset && second != nullptr) {
            return Loaded::Success(second);
        }

        return Loaded::Failure(ErrorCode::NotFound);
    }

    const nodegraph::GraphDocument* called = nullptr;
    const nodegraph::GraphDocument* second = nullptr;
};

nodegraph::GraphPinValue TextValue(StringView text) noexcept {
    nodegraph::GraphPinValue value;
    value.kind = nodegraph::GraphPinValueKind::Text;
    value.text = text;
    return value;
}

nodegraph::GraphPinValue EnumValue(int64 number) noexcept {
    nodegraph::GraphPinValue value;
    value.kind = nodegraph::GraphPinValueKind::Enum;
    value.enumValue = number;
    return value;
}

nodegraph::GraphPinValue FloatValue(double number) noexcept {
    nodegraph::GraphPinValue value;
    value.kind = nodegraph::GraphPinValueKind::Float;
    value.components[0] = number;
    return value;
}

// Scale을 곱한 그림과 그 반전을 내는 그래프다. Scale의 기본값은 0.5다.
struct CalledDocument : TextureDocument {
    explicit CalledDocument(TextureToolsEnv& environment) noexcept : TextureDocument(environment) {
        const Guid image = Add("Texture.InputImage");
        const Guid scale = Add("Texture.InputFloat");
        const Guid product = Add("Texture.Multiply");
        const Guid invert = Add("Texture.Invert");
        const Guid result = Add("Texture.Output");
        const Guid inverse = Add("Texture.Output");
        ready = Set(scale, "Default", FloatValue(0.5)) && Set(scale, "Name", TextValue("Scale")) &&
                Set(result, "Name", TextValue("Result")) &&
                Set(inverse, "Name", TextValue("Inverse")) && ready;
        Connect(image, "Output", product, "A");
        Connect(scale, "Output", product, "B");
        Connect(product, "Output", invert, "Image");
        Connect(product, "Output", result, "Image");
        Connect(invert, "Output", inverse, "Image");
    }
};

// asset을 부르는 노드를 더하고 called의 핀을 갖게 한다.
Guid AddCall(TextureDocument& document, AssetId asset,
             const nodegraph::GraphDocument& called) noexcept {
    const Guid call = document.Add("Texture.Graph");
    nodegraph::GraphPinValue value;
    value.kind = nodegraph::GraphPinValueKind::Asset;
    value.asset = asset.value;
    CHECK(document.Set(call, "Graph", value));
    nodegraph::GraphCommandList list(document.env.allocator);
    CHECK(AddTextureGraphCallCommands(document.env.allocator, document.env.nodes,
                                      TextureMainGraphId, document.Node(call), &called, list));
    CHECK(list.Size() == 1);
    CHECK(document.Node(call).properties.bytes.TryAppend(list.View()[0].bytes.View()));
    return call;
}

} // namespace

TEST(TextureGraphCall_PinsComeFromTheCalledGraph) {
    TextureToolsEnv env;
    CalledDocument called(env);
    TextureDocument document(env);
    const Guid call = AddCall(document, CalledAsset, called.document);
    const nodegraph::GraphReadView view(document.document, env.nodes.Registry());
    nodegraph::PinList pins(env.allocator);
    CHECK(called.ready && document.ready);
    CHECK(view.CollectPins(document.Main(), document.Node(call), pins) && pins.Size() == 5);
    const nodegraph::PinDescriptor* scale = pins.Find(env.Intern("In Float Scale"));
    CHECK(scale != nullptr && scale->displayName == StringView("Scale") &&
          scale->direction == nodegraph::PinDirection::Input);
    CHECK(pins.Find(env.Intern("In Image Image")) != nullptr &&
          pins.Find(env.Intern("Out Result")) != nullptr &&
          pins.Find(env.Intern("Out Inverse")) != nullptr);

    // 비워 둔 핀은 부른 그래프의 기본값을 보인다.
    nodegraph::GraphPinValueQuery query;
    query.view = &view;
    query.node = &document.Node(call);
    query.pin = env.Intern("In Float Scale");
    query.type = static_cast<nodegraph::PinTypeId>(TexturePinType::Float);
    query.allocator = &env.allocator;
    nodegraph::GraphPinValueInfo info;
    CHECK(env.nodes.Registry().FindSchema(document.document.domain)->DescribePinValue(query, info));
    CHECK(info.defaultValue.components[0] == 0.5);

    // 이미 같은 핀이면 바꿀 것이 없다.
    nodegraph::GraphCommandList list(env.allocator);
    GraphLoader loader;
    loader.called = &called.document;
    CHECK(RefreshTextureGraphCalls(env.allocator, env.nodes, document.document, loader, list) &&
          list.Size() == 0);
}

TEST(TextureGraphCall_RunsTheCalledGraph) {
    TextureToolsEnv env;
    CalledDocument called(env);
    TextureDocument document(env);
    const Guid call = AddCall(document, CalledAsset, called.document);
    const Guid gradient = document.Add("Texture.Gradient");
    const Guid output = document.Add("Texture.Output");
    document.Connect(gradient, "Output", call, "In Image Image");
    document.Connect(call, "Out Inverse", output, "Image");
    GraphLoader loader;
    loader.called = &called.document;
    const TextureEvaluation source(document, gradient, CallSize, CallSize, 0, &loader);
    const TextureEvaluation inverse(document, output, CallSize, CallSize, 0, &loader);
    const TextureEvaluation result(document, call, CallSize, CallSize, 0, &loader);
    CHECK(source.IsOk() && inverse.IsOk() && result.IsOk());
    const float value = source.At(20, 3).r;
    CHECK(value > 0.0f && math::Abs(result.At(20, 3).r - value * 0.5f) < 1.0e-5f);
    CHECK(math::Abs(inverse.At(20, 3).r - (1.0f - value * 0.5f)) < 1.0e-5f);

    // 부르는 쪽의 값이 기본값보다 먼저다.
    const Guid number = document.Add("Texture.Float");
    CHECK(document.Set(number, "Value", FloatValue(0.25)));
    document.Connect(number, "Output", call, "In Float Scale");
    const TextureEvaluation scaled(document, call, CallSize, CallSize, 0, &loader);
    CHECK(scaled.IsOk() && math::Abs(scaled.At(20, 3).r - value * 0.25f) < 1.0e-5f);

    // 지문은 부른 그래프의 값도 따라간다.
    TextureGraphEvaluator evaluator(env.allocator, env.nodes);
    evaluator.SetLoader(&loader);
    TextureGraphProblem problem;
    uint64 before = 0;
    uint64 after = 0;
    CHECK(evaluator.Open(document.document, problem) && evaluator.Sign(output, before, problem));
    called.Main().nodes[3].type = env.Intern("Texture.Square");
    CHECK(evaluator.Open(document.document, problem) && evaluator.Sign(output, after, problem));
    CHECK(before != after);
}

TEST(TextureGraphCall_NestsAndRejectsLoops) {
    TextureToolsEnv env;
    CalledDocument inner(env);
    TextureDocument middle(env);
    const Guid input = middle.Add("Texture.InputImage");
    const Guid nested = AddCall(middle, SecondAsset, inner.document);
    const Guid middleOutput = middle.Add("Texture.Output");
    middle.Connect(input, "Output", nested, "In Image Image");
    middle.Connect(nested, "Out Result", middleOutput, "Image");
    TextureDocument document(env);
    const Guid call = AddCall(document, CalledAsset, middle.document);
    const Guid gradient = document.Add("Texture.Gradient");
    document.Connect(gradient, "Output", call, "In Image Image");
    GraphLoader loader;
    loader.called = &middle.document;
    loader.second = &inner.document;
    const TextureEvaluation source(document, gradient, CallSize, CallSize, 0, &loader);
    const TextureEvaluation result(document, call, CallSize, CallSize, 0, &loader);
    CHECK(source.IsOk() && result.IsOk() &&
          math::Abs(result.At(20, 3).r - source.At(20, 3).r * 0.5f) < 1.0e-5f);

    // 부른 그래프가 자기를 부르면 문서의 부르는 노드가 문제다.
    loader.second = &middle.document;
    const TextureEvaluation loop(document, call, CallSize, CallSize, 0, &loader);
    CHECK(!loop.IsOk());
    loader.second = nullptr;
    const TextureEvaluation missing(document, call, CallSize, CallSize, 0, &loader);
    CHECK(!missing.IsOk() && missing.problem.kind == TextureGraphProblemKind::GraphNotLoaded &&
          missing.problem.node == call);

    TextureDocument self(env);
    const Guid selfCall = AddCall(self, CalledAsset, inner.document);
    loader.called = &self.document;
    const TextureEvaluation calls(self, selfCall, CallSize, CallSize, 0, &loader);
    CHECK(!calls.IsOk() && calls.problem.kind == TextureGraphProblemKind::GraphCallsItself &&
          calls.problem.node == selfCall);
}

TEST(TextureGraphCall_WithoutGraphIsBlack) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid call = document.Add("Texture.Graph");
    const TextureEvaluation evaluation(document, call, CallSize, CallSize);
    CHECK(evaluation.IsOk() && evaluation.At(0, 0) == LinearColor::Black());
}

TEST(TextureGraphCall_RecordsTheCalledGraphForTheGpu) {
    TextureToolsEnv env;
    CalledDocument called(env);
    TextureDocument document(env);
    const Guid call = AddCall(document, CalledAsset, called.document);
    const Guid gradient = document.Add("Texture.Gradient");
    document.Connect(gradient, "Output", call, "In Image Image");
    GraphLoader loader;
    loader.called = &called.document;
    TextureGraphEvaluator evaluator(env.allocator, env.nodes);
    evaluator.SetLoader(&loader);
    TextureGraphProblem problem;
    TextureGraphProgram program(env.allocator);
    CHECK(evaluator.Open(document.document, problem) &&
          evaluator.Record(call, 0, CallSize, CallSize, program, problem));
    // 그림을 그대로 넘기는 노드는 계산을 더하지 않는다: Gradient와 Multiply뿐이다.
    CHECK(program.passes.Size() == 2);
}

TEST(TextureGraphOutput_SharesConnectedSettings) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid settings = document.Add("Texture.OutputSettings");
    const Guid reroute = document.Add("Graph.Reroute");
    const Guid shared = document.Add("Texture.Output");
    const Guid own = document.Add("Texture.Output");
    CHECK(document.Set(settings, "Width", EnumValue(256)) &&
          document.Set(settings, "Kind",
                       EnumValue(static_cast<int64>(TextureOutputKind::Grayscale))) &&
          document.Set(shared, "Width", EnumValue(512)) &&
          document.Set(own, "Name", TextValue("Own")) &&
          document.Set(own, "Width", EnumValue(128)));
    document.Connect(settings, "Settings", reroute, "In");
    document.Connect(reroute, "Out", shared, "Settings");
    TextureGraphEvaluator evaluator(env.allocator, env.nodes);
    Array<TextureGraphOutput> outputs(env.allocator);
    TextureGraphProblem problem;
    CHECK(evaluator.Open(document.document, problem) &&
          evaluator.CollectOutputs(outputs, problem) && outputs.Size() == 2);
    CHECK(outputs[0].width == 256 && outputs[0].height == DefaultTextureOutputSize &&
          outputs[0].kind == TextureOutputKind::Grayscale);
    CHECK(outputs[1].width == 128 && outputs[1].kind == TextureOutputKind::Color);
    const TextureEvaluation image(document, shared, CallSize, CallSize);
    CHECK(image.IsOk());
}

} // namespace texture_graph_call_tests_file
