#include "TerrainMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialOutputProperties.generated.h>

// 지형 출력 노드(grass, 물리 재질)의 번역 시험이다(Docs/Design/Terrain 14.6.3절): 번호와 연결 없는
// 입력, 최대 수, 물리 재질이 빈 원소, 물리 재질의 출력을 읽는 곳이 없다는 Warning.
namespace rocks::terrain_material_test {

namespace terrain_output_tests_file {

namespace {

constexpr float OutputValue = 0.75f;
constexpr Guid PhysicalMaterialAsset{0x504859534d4154ull, 1};
constexpr Guid GrassTypeAsset{0x4752415353ull, 1};
constexpr usize NoOpenInput = static_cast<usize>(-1);

// index번째 grass 입력의 이름이다("Grass0", "Grass1", …).
Name GrassName(TranslatorEnv& env, usize index) noexcept {
    SystemAllocator scratch;
    StringBuilder<> text(scratch);
    text << "Grass" << index;
    return text.Status() ? env.Intern(text.View()) : Name{};
}

// grass 종류가 count개인 출력이다. open은 연결하지 않고 empty는 에셋을 비운다.
Guid AddGrassOutput(GraphFixture& fixture, usize count, usize open = NoOpenInput,
                    usize empty = NoOpenInput) noexcept {
    TranslatorEnv& env = fixture.env;
    TerrainGrassOutputProperties properties(env.allocator);
    for (usize index = 0; index < count; ++index) {
        TerrainGrassInput input;
        input.id = ElementId(index);
        input.name = GrassName(env, index);
        if (index != empty) {
            input.grassType.assetId = AssetId{GrassTypeAsset};
        }

        fixture.ready = properties.grassTypes.TryPushBack(input).IsOk() && fixture.ready;
    }

    const Guid node = fixture.Add(TerrainGrassOutputNodeType, env.Save(properties));
    for (usize index = 0; index < count; ++index) {
        if (index != open) {
            fixture.Connect(AddConstant(fixture, OutputValue), "Result", node,
                            TerrainPinKey(env, GrassPinPrefix, index));
        }
    }

    return node;
}

// 물리 재질이 count개인 출력이다. open은 연결하지 않고 empty는 에셋을 비운다.
Guid AddPhysicalOutput(GraphFixture& fixture, usize count, usize open = NoOpenInput,
                       usize empty = NoOpenInput) noexcept {
    TranslatorEnv& env = fixture.env;
    TerrainPhysicalMaterialOutputProperties properties(env.allocator);
    for (usize index = 0; index < count; ++index) {
        TerrainPhysicalMaterialInput input;
        input.id = ElementId(index);
        if (index != empty) {
            input.physicalMaterial.assetId = AssetId{PhysicalMaterialAsset};
        }

        fixture.ready = properties.inputs.TryPushBack(input).IsOk() && fixture.ready;
    }

    const Guid node = fixture.Add(TerrainPhysicalMaterialOutputNodeType, env.Save(properties));
    for (usize index = 0; index < count; ++index) {
        if (index != open) {
            fixture.Connect(AddConstant(fixture, OutputValue), "Result", node,
                            TerrainPinKey(env, PhysicalMaterialPinPrefix, index));
        }
    }

    return node;
}

usize UnreadWarnings(const MaterialTranslation& out) noexcept {
    return CountDiagnostics(out, MaterialDiagnosticCode::PrerequisiteMissing,
                            nodegraph::GraphDiagnosticSeverity::Warning);
}

usize UnsetWarnings(const MaterialTranslation& out) noexcept {
    return CountDiagnostics(out, MaterialDiagnosticCode::InvalidProperty,
                            nodegraph::GraphDiagnosticSeverity::Warning);
}

// slot 결과의 첫 성분 상수다(결과가 없거나 상수가 아니면 −1).
float OutputConstant(const MaterialTranslation& out, StringView slot) noexcept {
    const IrResult* result = FindResult(out, slot);
    return result != nullptr && ValueOf(out, result->value).op == IrOp::Constant
               ? FloatOf(ValueOf(out, result->value), 0)
               : -1.0f;
}

} // namespace

// grass의 번호는 배열 순서이고 연결이 없는 입력은 0이다.
TEST(TerrainOutputs_GrassWeights) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    AddGrassOutput(fixture, 3, 1);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    REQUIRE(out.succeeded);
    CHECK(OutputConstant(out, "GrassWeight0") == OutputValue);
    CHECK(OutputConstant(out, "GrassWeight1") == 0.0f);
    CHECK(OutputConstant(out, "GrassWeight2") == OutputValue);
    CHECK(UnreadWarnings(out) == 0);
    CHECK(UnsetWarnings(out) == 0);
}

// 종류가 빈 원소는 지형이 이름으로 채울 수 있으므로 Warning이고 번역은 된다.
TEST(TerrainOutputs_GrassTypeNotSet) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    AddGrassOutput(fixture, 3, NoOpenInput, 1);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    CHECK(out.succeeded);
    CHECK(OutputConstant(out, "GrassWeight1") == OutputValue);
    CHECK(UnsetWarnings(out) == 1);
    CHECK(HasMessage(out, "Grass type not set."));
}

// 겹친 이름은 대소문자를 가리지 않고 뒤의 입력마다 알린다. 이름이 빈 입력은 겹치지 않는다. 출력은
// 그대로 낸다.
TEST(TerrainOutputs_RepeatedGrassNames) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    GraphFixture fixture(env);
    TerrainGrassOutputProperties properties(env.allocator);
    const StringView names[] = {"Meadow", "", "Fern", "", "mEADOW", "Meadow"};
    for (const StringView name : names) {
        TerrainGrassInput input;
        input.id = ElementId(properties.grassTypes.Size());
        input.name = name.IsEmpty() ? Name{} : env.Intern(name);
        input.grassType.assetId = AssetId{GrassTypeAsset};
        REQUIRE(properties.grassTypes.TryPushBack(input));
    }

    const Guid node = fixture.Add(TerrainGrassOutputNodeType, env.Save(properties));
    for (usize index = 0; index < properties.grassTypes.Size(); ++index) {
        fixture.Connect(AddConstant(fixture, OutputValue), "Result", node,
                        TerrainPinKey(env, GrassPinPrefix, index));
    }

    MaterialTranslation out(env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    CHECK(out.succeeded);
    CHECK(UnsetWarnings(out) == 2);
    CHECK(HasMessage(out, "Another input has the same grass name, so terrain ignores this input."));
    CHECK(OutputConstant(out, "GrassWeight5") == OutputValue);
}

// 물리 재질의 입력은 모두 연결해야 하고 재질이 비면 오류다.
TEST(TerrainOutputs_PhysicalMaterials) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    AddPhysicalOutput(fixture, 2);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    REQUIRE(out.succeeded);
    CHECK(OutputConstant(out, "PhysicalMaterial0") == OutputValue);
    CHECK(OutputConstant(out, "PhysicalMaterial1") == OutputValue);
    CHECK(UnreadWarnings(out) == 1);

    GraphFixture open(scene.env);
    const Guid openNode = AddPhysicalOutput(open, 2, 1);
    MaterialTranslation openOut(scene.env.allocator);
    REQUIRE(scene.Translate(open, openOut));
    CHECK(HasOnlyErrorAt(openOut, MaterialDiagnosticCode::MissingInput, openNode));
    CHECK(HasMessage(openOut, "Input missing"));

    GraphFixture empty(scene.env);
    const Guid emptyNode = AddPhysicalOutput(empty, 2, NoOpenInput, 1);
    MaterialTranslation emptyOut(scene.env.allocator);
    REQUIRE(scene.Translate(empty, emptyOut));
    CHECK(HasOnlyErrorAt(emptyOut, MaterialDiagnosticCode::InvalidProperty, emptyNode));
    CHECK(HasMessage(emptyOut, "Physical material not set."));
    CHECK(UnreadWarnings(emptyOut) == 0);
}

// 최대 수까지는 되고 하나라도 넘으면 오류다.
TEST(TerrainOutputs_InputLimits) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    for (const bool grass : {true, false}) {
        const usize maximum =
            grass ? MaxTerrainGrassOutputInputs : MaxTerrainPhysicalMaterialOutputInputs;
        for (const usize count : {maximum, maximum + 1}) {
            GraphFixture fixture(scene.env);
            const Guid node =
                grass ? AddGrassOutput(fixture, count) : AddPhysicalOutput(fixture, count);
            MaterialTranslation out(scene.env.allocator);
            REQUIRE(scene.Translate(fixture, out));
            CHECK(out.succeeded == (count == maximum));
            CHECK(UnreadWarnings(out) == (!grass && count == maximum ? 1u : 0u));
            if (count > maximum) {
                CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::BudgetExceeded, node));
            }
        }
    }
}

} // namespace terrain_output_tests_file

} // namespace rocks::terrain_material_test
