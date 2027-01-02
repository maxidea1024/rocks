#include "TextureGraphToolsTestEnv.h"

#include <TextureGraphTools/TextureGraphProgram.h>
#include <TextureGraphTools/TextureImageLoader.h>
#include <TextureGraphTools/TextureNodeOptions.h>

// 머티리얼과 머티리얼 함수를 굽는 노드의 시험이다(Docs/Design/TextureGraph.ko.md 5.8절). 굽는 일은
// loader의 몫이라 정한 그림을 주는 loader를 쓴다.
namespace texture_graph_material_tests_file {

using namespace texture_graph_tools_test_env;

namespace {

constexpr uint32 MaterialTestSize = 32;
constexpr AssetId BakedMaterial{Guid{0x5458424B4D415431ull, 1}};
constexpr LinearColor BakedColor{0.25f, 0.5f, 0.75f, 1.0f};

class MaterialLoader final : public TextureImageLoader {
public:
    Result<void> LoadTexture(AssetId /*texture*/, TextureImage& /*out*/) noexcept override {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> LoadMaterial(const TextureMaterialRequest& request,
                              TextureImage& out) noexcept override {
        last = request;
        ++asked;
        return error == ErrorCode::None ? out.TrySetConstant(BakedColor)
                                        : Result<void>::Failure(error);
    }

    TextureMaterialRequest last;
    uint32 asked = 0;
    ErrorCode error = ErrorCode::None;
};

bool SetAsset(TextureDocument& document, Guid node, StringView pin) noexcept {
    nodegraph::GraphPinValue value;
    value.asset = BakedMaterial.value;
    return document.Set(node, pin, value);
}

} // namespace

TEST(TextureGraphMaterial_AsksTheLoaderForTheAttribute) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid node = document.Add("Texture.Material");
    REQUIRE(SetAsset(document, node, "Material") &&
            document.SetInteger(node, "Attribute",
                                static_cast<int64>(TextureMaterialAttribute::Roughness)));
    MaterialLoader loader;
    const TextureEvaluation baked(document, node, MaterialTestSize, MaterialTestSize * 2, 0,
                                  &loader);
    CHECK(baked.IsOk() && baked.At(3, 5) == BakedColor);
    CHECK(loader.last.asset == BakedMaterial && !loader.last.isFunction);
    CHECK(loader.last.attribute == TextureMaterialAttribute::Roughness);
    CHECK(loader.last.width == MaterialTestSize && loader.last.height == MaterialTestSize * 2);

    const Guid function = document.Add("Texture.MaterialFunction");
    REQUIRE(SetAsset(document, function, "Function") && document.SetInteger(function, "Index", 3));
    const TextureEvaluation called(document, function, MaterialTestSize, MaterialTestSize, 0,
                                   &loader);
    CHECK(called.IsOk() && loader.last.isFunction && loader.last.output == 3);
}

TEST(TextureGraphMaterial_SaysWhyItHasNoImage) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid node = document.Add("Texture.Material");
    MaterialLoader loader;
    // 고르지 않았으면 검정이고 묻지 않는다.
    const TextureEvaluation empty(document, node, MaterialTestSize, MaterialTestSize, 0, &loader);
    CHECK(empty.IsOk() && empty.At(0, 0) == LinearColor::Black() && loader.asked == 0);

    REQUIRE(SetAsset(document, node, "Material"));
    loader.error = ErrorCode::NotReady;
    const TextureEvaluation waiting(document, node, MaterialTestSize, MaterialTestSize, 0, &loader);
    CHECK(!waiting.IsOk() && waiting.problem.node == node);
    CHECK(waiting.problem.kind == TextureGraphProblemKind::MaterialNotReady);

    loader.error = ErrorCode::Unsupported;
    const TextureEvaluation refused(document, node, MaterialTestSize, MaterialTestSize, 0, &loader);
    CHECK(refused.problem.kind == TextureGraphProblemKind::MaterialNotLoaded);
    const TextureEvaluation alone(document, node, MaterialTestSize, MaterialTestSize);
    CHECK(alone.problem.kind == TextureGraphProblemKind::MaterialNotLoaded);
}

// GPU에는 구운 그림을 올린다.
TEST(TextureGraphMaterial_RecordsTheBakedImage) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid material = document.Add("Texture.Material");
    const Guid gradient = document.Add("Texture.Gradient");
    const Guid product = document.Add("Texture.Multiply");
    REQUIRE(SetAsset(document, material, "Material"));
    document.Connect(material, "Output", product, "A");
    document.Connect(gradient, "Output", product, "B");
    MaterialLoader loader;
    TextureGraphEvaluator evaluator(env.allocator, env.nodes);
    evaluator.SetLoader(&loader);
    TextureGraphProblem problem;
    TextureGraphProgram program(env.allocator);
    CHECK(document.ready && evaluator.Open(document.document, problem) &&
          evaluator.Record(product, 0, MaterialTestSize, MaterialTestSize, program, problem));
    CHECK(!program.IsConstant() && loader.asked == 1);
}

} // namespace texture_graph_material_tests_file
