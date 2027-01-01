#include "ExchangeMaterialGraphTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <ObjectSerialization/StructRecord.h>
#include <RenderTraceMaterial/RenderTraceMaterialModule.h>
#include <RenderTraceMaterial/RenderTraceMaterialNodes.h>
#include <RenderTraceMaterial/RenderTracePhysicalMaterialOutputProperties.generated.h>

// UE RenderTrace 플러그인의 물리 재질 출력 노드를 옮기는 시험이다(Docs/Design/UnrealExchange 8.7절
// 15번, 19.3절 2번): 재질과 연결, 이번 임포트에 없는 재질, 머티리얼의 재질 목록 설정, 모듈이 없을
// 때.
namespace rocks::exchange_render_trace_material_test {

using namespace rocks::exchange_material_test;

namespace {

constexpr StringView InputPinPrefix = "M_";
constexpr StringView RockMaterialPath = "/Game/Physics/PM_Rock.PM_Rock";
constexpr AssetId RockMaterialId{Guid{0x5254ull, 1}};
// data.nodes 번호다.
constexpr uint64 OutputIndex = 1;
constexpr StringView TraceNodes =
    R"([{"name": "A", "class": "MaterialExpressionConstant", "position": [0, 0], "inputs": [],)"
    R"( "outputs": [{"name": "", "mask": null}], "properties": {"R": 0.25}},)"
    R"( {"name": "Trace", "class": "MaterialExpressionPhysicalMaterialOutput",)"
    R"( "position": [200, 0], "inputs": [{"name": "PM_Rock", "from": {"node": "A",)"
    R"( "output": 0}, "mask": null}, {"name": "PM_Lost", "from": {"node": "A", "output": 0},)"
    R"( "mask": null}], "outputs": [], "properties": {"Inputs": [{"PhysicalMaterial":)"
    R"( {"objectPath": "/Game/Physics/PM_Rock.PM_Rock"}}, {"PhysicalMaterial":)"
    R"( {"objectPath": "/Game/Physics/PM_Lost.PM_Lost"}}]}}])";
constexpr StringView TraceOutputs =
    R"([{"name": "Metallic", "from": {"node": "A", "output": 0}, "mask": null, "constant": null}])";
constexpr StringView TraceMaterials = R"([{"objectPath": "/Game/Physics/PM_Rock.PM_Rock"}])";

// 노드와 그 속성 타입을 더한 그래프 환경과 교환 에셋이다.
struct TraceExchangeScene {
    explicit TraceExchangeScene(Allocator& allocator, bool withModule = true) noexcept
        : allocator(allocator), env(allocator), library(allocator), bundle(allocator),
          references(allocator) {
        String path(allocator);
        ready = env.ready && (!withModule || AddNodes()) &&
                OpenFixture(allocator, "Golden.rxbundle", bundle) &&
                path.TryAssign(RockMaterialPath) && references.Insert(Move(path), RockMaterialId);
    }

    bool AddNodes() noexcept {
        auto registered = material::RegisterMaterialNodes(RenderTraceMaterialNodes(), library);
        if (!registered || !RegisterRenderTraceMaterialTypes(env.modules)) {
            return false;
        }

        registration = Move(registered.Value());
        auto current = library.Current();
        if (!current) {
            return false;
        }

        nodes = Move(current.Value());
        bool added = true;
        for (const material::MaterialNodeGroup& group : nodes->RegisteredGroups()) {
            added =
                added &&
                env.nodes.RegisterGroups(env.registry, env.schema, group.definitions, {}) &&
                env.nodes.RegisterGroups(env.registry, env.functionSchema, group.definitions, {});
        }

        return added;
    }

    const ExchangeAsset* Golden() noexcept {
        const uint32 golden = FindAsset(bundle, GoldenMaterialPath);
        return golden < bundle.Assets().Size() ? &bundle.Assets()[golden] : nullptr;
    }

    void Translate(Attempt& out) noexcept {
        const JsonEdit edits[] = {{"data.nodes", TraceNodes}, {"data.outputs", TraceOutputs}};
        if (const ExchangeAsset* golden = Golden(); golden != nullptr) {
            RunWith(env, allocator, *golden, edits, out, &references, false, false);
        }
    }

    Allocator& allocator;
    GraphEnv env;
    material::MaterialNodeLibrary library;
    material::MaterialNodeRegistration registration;
    SharedPtr<const material::MaterialNodeSnapshot> nodes;
    ExchangeBundle bundle;
    OrderedMap<String, AssetId> references;
    bool ready = false;
};

} // namespace

// 입력 배열과 연결이 순서대로 옮겨진다. 이번 임포트에 없는 재질은 그 칸만 비우고 경고한다.
TEST(UnrealExchange_RenderTraceMaterialNode) {
    SystemAllocator allocator;
    {
        TraceExchangeScene scene(allocator);
        REQUIRE(scene.ready);
        GraphEnv& env = scene.env;
        Attempt attempt(allocator);
        scene.Translate(attempt);
        REQUIRE(attempt.prepared && attempt.error == ErrorCode::None);
        CHECK(SchemaClean(env, allocator, attempt));
        const nodegraph::GraphNode* constant = FindType(env, attempt, "Material.Constant");
        const nodegraph::GraphNode* output =
            FindType(env, attempt, RenderTracePhysicalMaterialOutputNodeType);
        REQUIRE(constant != nullptr && output != nullptr);
        auto lease = env.types.AcquireValueType(
            GeneratedType<RenderTracePhysicalMaterialOutputProperties>::Id(), TypeKind::Struct);
        REQUIRE(lease);
        RenderTracePhysicalMaterialOutputProperties properties(allocator);
        REQUIRE(LoadStructRecord(allocator, env.objects, env.access,
                                 output->properties.bytes.View(), lease.Value(), &properties));
        REQUIRE(properties.inputs.Size() == 2);
        CHECK(properties.inputs[0].physicalMaterial.assetId == RockMaterialId);
        CHECK(properties.inputs[1].physicalMaterial.assetId == AssetId{});
        CHECK(!(properties.inputs[0].id == properties.inputs[1].id));
        for (const RenderTracePhysicalMaterialInput& input : properties.inputs) {
            auto key = material::MaterialGuidPinKey(env.names, InputPinPrefix, input.id);
            REQUIRE(key);
            auto text = env.names.Acquire(key.Value());
            REQUIRE(text);
            CHECK(HasEdge(env, attempt, constant, "Result", output, text.Value().View()));
        }

        REQUIRE(attempt.warnings.Size() == 1);
        CHECK(CountWarningKey(attempt, AssetDiagnosticCode::UnsupportedSetting,
                              "PhysicalMaterial") == 1);
        CHECK(attempt.warnings[0].detail == OutputIndex);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 머티리얼 설정의 재질 목록은 UE가 노드에서 만든 사본이라 경고 없이 버린다.
TEST(UnrealExchange_RenderTraceMaterialListIsDerived) {
    SystemAllocator allocator;
    {
        TraceExchangeScene scene(allocator);
        REQUIRE(scene.ready);
        const ExchangeAsset* golden = scene.Golden();
        REQUIRE(golden != nullptr);
        Attempt attempt(allocator);
        const JsonEdit edits[] = {{"settings.RenderTracePhysicalMaterialOutputs", TraceMaterials}};
        REQUIRE(Edit(allocator, *golden, {}, edits, attempt.edited));
        ExchangeMaterialSettingsInput input;
        input.asset = &attempt.edited.asset;
        input.registry = &scene.env.objects;
        input.access = scene.env.access;
        Array<ExchangeSettingWarning> warnings(allocator);
        ExchangeMaterialFailure failure;
        REQUIRE(TranslateExchangeMaterialSettings(input, attempt.traits, attempt.usage,
                                                  attempt.preview, warnings, failure));
        CHECK(warnings.IsEmpty());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 모듈이 노드를 등록하지 않은 프로그램에서는 번역 못 한 노드다.
TEST(UnrealExchange_RenderTraceMaterialNeedsModule) {
    SystemAllocator allocator;
    {
        TraceExchangeScene scene(allocator, false);
        REQUIRE(scene.ready);
        Attempt attempt(allocator);
        scene.Translate(attempt);
        CHECK(attempt.prepared && attempt.error == ErrorCode::Unsupported);
        CHECK(attempt.failure.code == AssetDiagnosticCode::UntranslatedMaterialNode);
        CHECK(CountWarnings(attempt, AssetDiagnosticCode::UntranslatedMaterialNode) == 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace rocks::exchange_render_trace_material_test
