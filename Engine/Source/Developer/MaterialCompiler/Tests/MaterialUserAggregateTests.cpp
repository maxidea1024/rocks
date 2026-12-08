#include <MaterialCompiler/MaterialAggregateSnapshot.h>
#include <MaterialCompiler/MaterialSourceProvider.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AggregateProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AggregateProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/BlendProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/BlendProperties.h>

#include "MaterialGraphFixture.h"
#include "MaterialIrEvaluator.h"

// 사용자 aggregate 시험이다(Docs/Design/MaterialSystem 6.12절 개정 88 — Aggregate 노드 UserDefined,
// UE MaterialIREmitter 사용자 aggregate): 칸 종류마다 기본값, 대입의 Cast(복제·자르기·0 채움),
// Prototype 이어 쓰기·형 검사 문구, 중첩 aggregate, 실행 중 선택의 칸별 선택(같은 칸은 접힘)·
// 표면 칸 거부, Blend의 칸별 혼합·형 불일치 문구, 배치 오류(이름 없음·중복·기본값 범위·모르는
// 종류·중첩 참조 없음), 순환·깊이 한도, 번역 의존 Aggregate를 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_user_aggregate_tests_file {

using namespace material_graph_fixture;
using namespace material_ir_evaluator;

namespace {

constexpr Guid WetId{0x41474752ull, 1};
constexpr Guid DryId{0x41474752ull, 2};
constexpr Guid OuterId{0x41474752ull, 3};
constexpr Guid InnerId{0x41474752ull, 4};
constexpr Guid SurfaceHolderId{0x41474752ull, 5};
// 공급에 없는 aggregate다.
constexpr Guid AbsentId{0x41474752ull, 9};
// 깊이 시험 사슬의 첫 id다(번호가 사슬 순서다).
constexpr uint64 ChainHigh = 0x43484149ull;
// 중첩 깊이 한도다(6.12절 개정 88 — 경로에 이만큼 있으면 더 들어가지 않는다).
constexpr usize NestingLimit = 64;
// 공급이 담는 snapshot 수 한도다(깊이 시험 사슬 + 여분).
constexpr usize MaxSnapshots = NestingLimit + 8;
constexpr float Tolerance = 1e-5f;
// float quiet NaN의 bit다(IEEE 754 binary32).
constexpr uint32 QuietNanBits = 0x7FC00000u;

float QuietNan() noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, &QuietNanBits, sizeof(value));
    return value;
}

// snapshot 포인터를 id로 공급하는 provider다.
class AggregateSources final : public MaterialSourceProvider {
public:
    void Add(Guid asset, const MaterialAggregateSnapshot& snapshot) noexcept {
        if (count_ < MaxSnapshots) {
            entries_[count_++] = Entry{asset, &snapshot};
        }
    }

    const MaterialGraphSnapshot* FindFunction(Guid) const noexcept override {
        return nullptr;
    }

    const MaterialGraphSnapshot* FindMaterial(Guid) const noexcept override {
        return nullptr;
    }

    const MaterialAggregateSnapshot* FindAggregate(Guid asset) const noexcept override {
        for (usize index = 0; index < count_; ++index) {
            if (entries_[index].asset == asset) {
                return entries_[index].snapshot;
            }
        }

        return nullptr;
    }

private:
    struct Entry {
        Guid asset;
        const MaterialAggregateSnapshot* snapshot = nullptr;
    };

    Entry entries_[MaxSnapshots];
    usize count_ = 0;
};

// MA_Wet: 칸 종류마다 하나다(기본값이 모두 만들어진다).
const MaterialAggregateSnapshotAttribute WetAttributes[] = {
    {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {0.5f, 0.0f, 0.0f, 0.0f}},
    {"Tint", MaterialAggregateAttributeType::Float3, Guid{}, {0.1f, 0.2f, 0.3f, 0.0f}},
    {"Count", MaterialAggregateAttributeType::UInt2, Guid{}, {3.0f, 4.0f, 0.0f, 0.0f}},
    {"Mask", MaterialAggregateAttributeType::Bool1, Guid{}, {1.0f, 0.0f, 0.0f, 0.0f}},
    {"Bent", MaterialAggregateAttributeType::Normal, Guid{}, {}},
    {"Model", MaterialAggregateAttributeType::ShadingModel, Guid{}, {}},
    {"Layer", MaterialAggregateAttributeType::MaterialAttributes, Guid{}, {}},
    {"Wide", MaterialAggregateAttributeType::Float4, Guid{}, {0.9f, 0.8f, 0.7f, 0.6f}},
};
const MaterialAggregateSnapshot WetSnapshot{"MA_Wet", WetAttributes};

const MaterialAggregateSnapshotAttribute DryAttributes[] = {
    {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {0.25f, 0.0f, 0.0f, 0.0f}}};
const MaterialAggregateSnapshot DrySnapshot{"MA_Dry", DryAttributes};

const MaterialAggregateSnapshotAttribute InnerAttributes[] = {
    {"Value", MaterialAggregateAttributeType::Float1, Guid{}, {0.7f, 0.0f, 0.0f, 0.0f}}};
const MaterialAggregateSnapshot InnerSnapshot{"MA_Inner", InnerAttributes};

const MaterialAggregateSnapshotAttribute OuterAttributes[] = {
    {"Inner", MaterialAggregateAttributeType::Aggregate, InnerId, {}},
    {"Scale", MaterialAggregateAttributeType::Float1, Guid{}, {2.0f, 0.0f, 0.0f, 0.0f}}};
const MaterialAggregateSnapshot OuterSnapshot{"MA_Outer", OuterAttributes};

// 표면 칸이 있는 aggregate다(선택 거부 시험).
const MaterialAggregateSnapshotAttribute SurfaceHolderAttributes[] = {
    {"Surface", MaterialAggregateAttributeType::SubstrateData, Guid{}, {}},
    {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {0.5f, 0.0f, 0.0f, 0.0f}}};
const MaterialAggregateSnapshot SurfaceHolderSnapshot{"MA_SurfaceHolder", SurfaceHolderAttributes};

void AddCommon(AggregateSources& sources) noexcept {
    sources.Add(WetId, WetSnapshot);
    sources.Add(DryId, DrySnapshot);
    sources.Add(InnerId, InnerSnapshot);
    sources.Add(OuterId, OuterSnapshot);
    sources.Add(SurfaceHolderId, SurfaceHolderSnapshot);
}

// UserDefined Aggregate 노드를 더한다(names가 동적 핀 — 입력 `<이름>`, 출력 `<이름>Out`).
Guid AddUser(GraphFixture& fixture, Guid asset, Span<const StringView> names) noexcept {
    AggregateProperties properties(fixture.env.allocator);
    properties.kind = AggregateKind::UserDefined;
    properties.userAggregate.assetId = AssetId{asset};
    for (StringView name : names) {
        (void)properties.attributeNames.TryPushBack(fixture.env.Intern(name));
    }

    return fixture.Add("Material.Aggregate", fixture.env.Save(properties));
}

Guid AddUser(GraphFixture& fixture, Guid asset, StringView name) noexcept {
    return AddUser(fixture, asset, Span<const StringView>(&name, 1));
}

// Unlit 표면의 emissive로 값 하나를 내보낸다(결과 Surface Emissive).
void EmitThroughUnlit(GraphFixture& fixture, Guid node, StringView pin) noexcept {
    const Guid unlit = fixture.Add("Material.SurfaceUnlit");
    fixture.Connect(node, pin, unlit, "EmissiveColor");
    fixture.Connect(unlit, "Result", OutputNodeId, "Surface");
}

bool TranslateWith(GraphFixture& fixture, const MaterialSourceProvider& sources,
                   MaterialTranslation& out) noexcept {
    MaterialTranslationInput input{fixture.document, fixture.env.catalog, fixture.env.names,
                                   Traits(),         TestAssetId,         {}};
    input.sources = &sources;
    return fixture.ready && TranslateMaterial(fixture.env.allocator, input, out).IsOk();
}

const IrResult* EmissiveResult(const MaterialTranslation& out) noexcept {
    for (const IrResult& result : out.module.Results()) {
        if (result.entry == IrEntry::Surface && result.slot == "Emissive") {
            return &result;
        }
    }

    return nullptr;
}

// Emissive 결과의 성분들이 expected인가(계산기로 상수 식을 푼다).
bool EmissiveIs(const MaterialTranslation& out, Span<const float> expected) noexcept {
    const IrResult* result = EmissiveResult(out);
    EvaluatedIr value;
    if (result == nullptr || !EvaluateIr(out, result->value, value)) {
        return false;
    }

    if (expected.Size() > MaxIrComponents) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        const float lane = value.count == 1 ? value.values[0] : value.values[index];
        const float difference = lane - expected[index];
        if (difference > Tolerance || difference < -Tolerance) {
            return false;
        }
    }

    return true;
}

bool EmissiveIs(const MaterialTranslation& out, float expected) noexcept {
    return EmissiveIs(out, Span<const float>(&expected, 1));
}

// id에서 닿는 식에 op가 있는가.
bool ReachesOp(const MaterialTranslation& out, IrValueId id, IrOp op, uint32 depth = 0) noexcept {
    if (id == NoIrValue || id >= out.module.Values().Size() || depth > MaxEvaluationDepth) {
        return false;
    }

    const IrValue& value = out.module.Values()[id];
    if (value.op == op) {
        return true;
    }

    for (uint8 at = 0; at < value.operandCount; ++at) {
        if (ReachesOp(out, value.operands[at], op, depth + 1)) {
            return true;
        }
    }

    return false;
}

bool HasMessage(const MaterialTranslation& out, StringView message) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        if (diagnostic.message.View() == message) {
            return true;
        }
    }

    return false;
}

// 진단 문구가 prefix로 시작하는가(암묵 변환 문구는 뒤에 " (<형> to <형>)"이 붙는다).
bool HasMessagePrefix(const MaterialTranslation& out, StringView prefix) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        const StringView message = diagnostic.message.View();
        if (message.ByteCount() >= prefix.ByteCount() &&
            StringView(message.Data(), prefix.ByteCount()) == prefix) {
            return true;
        }
    }

    return false;
}

usize DependencyCount(const MaterialTranslation& out, Guid asset) noexcept {
    usize count = 0;
    for (const MaterialTranslationDependency& dependency : out.dependencies) {
        count += dependency.role == MaterialDependencyRole::Aggregate && dependency.asset == asset
                     ? 1
                     : 0;
    }

    return count;
}

// 한 aggregate 하나(asset·snapshot)로 Roughness 하나만 내보내는 그래프를 번역한다(배치 오류 시험).
bool TranslateLayout(TranslatorEnv& env, Guid asset, const MaterialAggregateSnapshot& snapshot,
                     MaterialTranslation& out, Guid* node = nullptr) noexcept {
    AggregateSources sources;
    sources.Add(asset, snapshot);
    GraphFixture fixture(env);
    const Guid user = AddUser(fixture, asset, "Roughness");
    EmitThroughUnlit(fixture, user, "RoughnessOut");
    if (node != nullptr) {
        *node = user;
    }

    return TranslateWith(fixture, sources, out);
}

} // namespace

// 칸 종류마다 기본값이 만들어지고, 연결 없는 칸 출력은 기본값이다. 번역 의존은 Aggregate 하나다.
TEST(MaterialUserAggregate_DefaultsAndDependency) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    AggregateSources sources;
    AddCommon(sources);
    const StringView names[] = {"Roughness", "Tint", "Wide"};
    for (usize index = 0; index < 3; ++index) {
        GraphFixture fixture(env);
        const Guid user = AddUser(fixture, WetId, names[index]);
        char pin[16] = {};
        const usize length = names[index].ByteCount();
        platform::MemoryCopy(pin, names[index].Data(), length);
        platform::MemoryCopy(pin + length, "Out", 3);
        EmitThroughUnlit(fixture, user, StringView(pin, length + 3));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        REQUIRE(out.succeeded);
        CHECK(DependencyCount(out, WetId) == 1);
        CHECK(out.dependencies.Size() == 1);
        if (index == 0) {
            CHECK(EmissiveIs(out, 0.5f));
        } else if (index == 1) {
            const float tint[] = {0.1f, 0.2f, 0.3f};
            CHECK(EmissiveIs(out, tint));
        } else {
            // float4 → emissive float3(앞 성분).
            const float wide[] = {0.9f, 0.8f, 0.7f};
            CHECK(EmissiveIs(out, wide));
        }
    }
}

// 대입은 UE Cast다: 스칼라는 복제, 넓히면 0 채움, 좁히면 앞 성분.
TEST(MaterialUserAggregate_AssignCast) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    AggregateSources sources;
    AddCommon(sources);
    {
        GraphFixture fixture(env);
        const Guid user = AddUser(fixture, WetId, "Tint");
        fixture.Connect(AddConstant(fixture, 0.25f), "Result", user, "Tint");
        EmitThroughUnlit(fixture, user, "TintOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        REQUIRE(out.succeeded);
        const float splat[] = {0.25f, 0.25f, 0.25f};
        CHECK(EmissiveIs(out, splat));
    }

    {
        GraphFixture fixture(env);
        const Guid user = AddUser(fixture, WetId, "Wide");
        Constant2Properties pair;
        pair.r = 0.4f;
        pair.g = 0.6f;
        fixture.Connect(fixture.Add("Material.Constant2", env.Save(pair)), "Result", user, "Wide");
        EmitThroughUnlit(fixture, user, "WideOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        REQUIRE(out.succeeded);
        const float padded[] = {0.4f, 0.6f, 0.0f};
        CHECK(EmissiveIs(out, padded));
    }

    {
        GraphFixture fixture(env);
        const Guid user = AddUser(fixture, WetId, "Roughness");
        Constant3Properties color;
        color.constant = LinearColor(0.15f, 0.35f, 0.55f, 1.0f);
        fixture.Connect(fixture.Add("Material.Constant3", env.Save(color)), "Result", user,
                        "Roughness");
        EmitThroughUnlit(fixture, user, "RoughnessOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        REQUIRE(out.succeeded);
        CHECK(EmissiveIs(out, 0.15f));
    }
}

// Prototype은 칸을 이어 쓰고 덮을 칸만 바꾼다. 다른 aggregate·aggregate 아닌 값은 UE 문구다.
TEST(MaterialUserAggregate_Prototype) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    AggregateSources sources;
    AddCommon(sources);
    {
        GraphFixture fixture(env);
        const Guid first = AddUser(fixture, WetId, "Roughness");
        fixture.Connect(AddConstant(fixture, 0.8f), "Result", first, "Roughness");
        const StringView names[] = {"Tint", "Roughness"};
        const Guid second = AddUser(fixture, WetId, names);
        fixture.Connect(first, "Result", second, "PrototypeInput");
        fixture.Connect(AddConstant(fixture, 0.1f), "Result", second, "Tint");
        EmitThroughUnlit(fixture, second, "RoughnessOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        REQUIRE(out.succeeded);
        CHECK(EmissiveIs(out, 0.8f));
    }

    {
        GraphFixture fixture(env);
        const Guid dry = AddUser(fixture, DryId, "Roughness");
        const Guid wet = AddUser(fixture, WetId, "Roughness");
        fixture.Connect(dry, "Result", wet, "PrototypeInput");
        EmitThroughUnlit(fixture, wet, "RoughnessOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        CHECK(!out.succeeded);
        CHECK(HasErrorAt(out, MaterialDiagnosticCode::TypeMismatch, wet));
        CHECK(HasMessage(out, "Expected a value of aggregate type 'MA_Wet', got a value of "
                              "aggregate type 'MA_Dry' instead."));
    }

    {
        GraphFixture fixture(env);
        const Guid wet = AddUser(fixture, WetId, "Roughness");
        fixture.Connect(AddConstant(fixture, 0.3f), "Result", wet, "PrototypeInput");
        EmitThroughUnlit(fixture, wet, "RoughnessOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        CHECK(!out.succeeded);
        CHECK(HasErrorAt(out, MaterialDiagnosticCode::TypeMismatch, wet));
        CHECK(HasMessage(out, "Expected an aggregate value, got a 'float' instead."));
    }
}

// 중첩 aggregate: 칸 기본값은 중첩의 기본값이고 둘 다 번역 의존이다. 다른 aggregate는 못 넣는다.
TEST(MaterialUserAggregate_Nested) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    AggregateSources sources;
    AddCommon(sources);
    {
        GraphFixture fixture(env);
        const Guid outer = AddUser(fixture, OuterId, "Inner");
        const Guid inner = AddUser(fixture, InnerId, "Value");
        fixture.Connect(outer, "InnerOut", inner, "PrototypeInput");
        EmitThroughUnlit(fixture, inner, "ValueOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        REQUIRE(out.succeeded);
        CHECK(EmissiveIs(out, 0.7f));
        CHECK(DependencyCount(out, OuterId) == 1);
        CHECK(DependencyCount(out, InnerId) == 1);
    }

    {
        GraphFixture fixture(env);
        const Guid wet = AddUser(fixture, WetId, "Roughness");
        const Guid outer = AddUser(fixture, OuterId, "Inner");
        fixture.Connect(wet, "Result", outer, "Inner");
        EmitThroughUnlit(fixture, outer, "ScaleOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        CHECK(!out.succeeded);
        CHECK(HasErrorAt(out, MaterialDiagnosticCode::TypeMismatch, outer));
        CHECK(HasMessage(out, "Cannot construct a 'MA_Inner' from a 'MA_Wet'."));
    }
}

// 실행 중 선택은 다른 칸만 고르고 같은 칸은 그대로다. 형이 다르면 UE 문구, 다른 표면 칸은 막는다.
TEST(MaterialUserAggregate_Select) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    AggregateSources sources;
    AddCommon(sources);
    const auto translate = [&](Guid firstAsset, Guid secondAsset, StringView pick, bool scalar,
                               MaterialTranslation& out, Guid& pass) noexcept {
        GraphFixture fixture(env);
        const Guid a = AddUser(fixture, firstAsset, "Roughness");
        fixture.Connect(AddConstant(fixture, 0.2f), "Result", a, "Roughness");
        pass = fixture.Add("Material.ShadowPassSwitch");
        fixture.Connect(a, "Result", pass, "Default");
        if (scalar) {
            fixture.Connect(AddConstant(fixture, 0.6f), "Result", pass, "Shadow");
        } else {
            const Guid b = AddUser(fixture, secondAsset, "Roughness");
            fixture.Connect(AddConstant(fixture, 0.8f), "Result", b, "Roughness");
            fixture.Connect(b, "Result", pass, "Shadow");
        }

        const Guid read = AddUser(fixture, firstAsset, pick);
        fixture.Connect(pass, "Result", read, "PrototypeInput");
        char pin[16] = {};
        platform::MemoryCopy(pin, pick.Data(), pick.ByteCount());
        platform::MemoryCopy(pin + pick.ByteCount(), "Out", 3);
        EmitThroughUnlit(fixture, read, StringView(pin, pick.ByteCount() + 3));
        return TranslateWith(fixture, sources, out);
    };

    Guid pass;
    MaterialTranslation roughness(env.allocator);
    REQUIRE(translate(WetId, WetId, "Roughness", false, roughness, pass));
    REQUIRE(roughness.succeeded);
    REQUIRE(EmissiveResult(roughness) != nullptr);
    CHECK(ReachesOp(roughness, EmissiveResult(roughness)->value, IrOp::Select));

    // 같은 칸(기본값 Tint)은 고르지 않는다(UE 같은 칸 접기).
    MaterialTranslation tint(env.allocator);
    REQUIRE(translate(WetId, WetId, "Tint", false, tint, pass));
    REQUIRE(tint.succeeded);
    REQUIRE(EmissiveResult(tint) != nullptr);
    CHECK(!ReachesOp(tint, EmissiveResult(tint)->value, IrOp::Select));
    const float tintDefault[] = {0.1f, 0.2f, 0.3f};
    CHECK(EmissiveIs(tint, tintDefault));

    MaterialTranslation mismatch(env.allocator);
    REQUIRE(translate(WetId, DryId, "Roughness", false, mismatch, pass));
    CHECK(!mismatch.succeeded);
    CHECK(HasErrorAt(mismatch, MaterialDiagnosticCode::TypeMismatch, pass));
    // 기대 형은 참 쪽(ShadowPassSwitch의 Shadow — b)이다.
    CHECK(HasMessage(mismatch, "Expected a value of aggregate type 'MA_Dry', got a value of "
                               "aggregate type 'MA_Wet' instead."));

    MaterialTranslation scalar(env.allocator);
    REQUIRE(translate(WetId, WetId, "Roughness", true, scalar, pass));
    CHECK(!scalar.succeeded);
    CHECK(HasErrorAt(scalar, MaterialDiagnosticCode::TypeMismatch, pass));
    CHECK(HasMessage(scalar, "Expected an aggregate value, got a 'float' instead."));

    // 표면 칸이 같으면(둘 다 기본 표면) 다른 칸만 고른다.
    {
        GraphFixture fixture(env);
        const Guid a = AddUser(fixture, SurfaceHolderId, "Roughness");
        fixture.Connect(AddConstant(fixture, 0.2f), "Result", a, "Roughness");
        const Guid b = AddUser(fixture, SurfaceHolderId, "Roughness");
        const Guid same = fixture.Add("Material.ShadowPassSwitch");
        fixture.Connect(a, "Result", same, "Default");
        fixture.Connect(b, "Result", same, "Shadow");
        const Guid read = AddUser(fixture, SurfaceHolderId, "Roughness");
        fixture.Connect(same, "Result", read, "PrototypeInput");
        EmitThroughUnlit(fixture, read, "RoughnessOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        CHECK(out.succeeded);
    }

    // 표면 칸이 다르면 고를 수 없다.
    GraphFixture surfaces(env);
    const Guid a = AddUser(surfaces, SurfaceHolderId, "Surface");
    surfaces.Connect(surfaces.Add("Material.SurfaceUnlit"), "Result", a, "Surface");
    const Guid b = AddUser(surfaces, SurfaceHolderId, "Roughness");
    const Guid surfacePass = surfaces.Add("Material.ShadowPassSwitch");
    surfaces.Connect(a, "Result", surfacePass, "Default");
    surfaces.Connect(b, "Result", surfacePass, "Shadow");
    const Guid read = AddUser(surfaces, SurfaceHolderId, "Roughness");
    surfaces.Connect(surfacePass, "Result", read, "PrototypeInput");
    EmitThroughUnlit(surfaces, read, "RoughnessOut");
    MaterialTranslation surfaceOut(env.allocator);
    REQUIRE(TranslateWith(surfaces, sources, surfaceOut));
    CHECK(!surfaceOut.succeeded);
    CHECK(HasErrorAt(surfaceOut, MaterialDiagnosticCode::TypeMismatch, surfacePass));
    CHECK(HasMessage(surfaceOut, "Cannot select values of type 'Substrate'"));
}

// Blend는 칸마다 pixel 방식이다(Blend는 lerp, UseA·UseB는 한쪽). 형이 다르면 UE 문구다.
TEST(MaterialUserAggregate_Blend) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    AggregateSources sources;
    AddCommon(sources);
    const auto translate = [&](Guid secondAsset, LayerBlendMode pixel, MaterialTranslation& out,
                               Guid& blend) noexcept {
        GraphFixture fixture(env);
        const Guid a = AddUser(fixture, WetId, "Roughness");
        fixture.Connect(AddConstant(fixture, 0.2f), "Result", a, "Roughness");
        const Guid b = AddUser(fixture, secondAsset, "Roughness");
        fixture.Connect(AddConstant(fixture, 0.6f), "Result", b, "Roughness");
        BlendProperties properties;
        properties.pixelAttributesBlendMode = pixel;
        // 정점 방식은 사용자 aggregate에 쓰이지 않는다(UE BlendAggregate).
        properties.vertexAttributesBlendMode = LayerBlendMode::UseA;
        blend = fixture.Add("Material.Blend", env.Save(properties));
        fixture.Connect(a, "Result", blend, "A");
        fixture.Connect(b, "Result", blend, "B");
        fixture.Connect(AddConstant(fixture, 0.5f), "Result", blend, "Alpha");
        const Guid read = AddUser(fixture, WetId, "Roughness");
        fixture.Connect(blend, "Result", read, "PrototypeInput");
        EmitThroughUnlit(fixture, read, "RoughnessOut");
        return TranslateWith(fixture, sources, out);
    };

    Guid blend;
    MaterialTranslation mixed(env.allocator);
    REQUIRE(translate(WetId, LayerBlendMode::Blend, mixed, blend));
    REQUIRE(mixed.succeeded);
    CHECK(EmissiveIs(mixed, 0.4f));

    MaterialTranslation useB(env.allocator);
    REQUIRE(translate(WetId, LayerBlendMode::UseB, useB, blend));
    REQUIRE(useB.succeeded);
    CHECK(EmissiveIs(useB, 0.6f));

    MaterialTranslation useA(env.allocator);
    REQUIRE(translate(WetId, LayerBlendMode::UseA, useA, blend));
    REQUIRE(useA.succeeded);
    CHECK(EmissiveIs(useA, 0.2f));

    MaterialTranslation mismatch(env.allocator);
    REQUIRE(translate(DryId, LayerBlendMode::Blend, mismatch, blend));
    CHECK(!mismatch.succeeded);
    CHECK(HasErrorAt(mismatch, MaterialDiagnosticCode::TypeMismatch, blend));
    CHECK(HasMessage(mismatch, "Cannot blend values of type 'MA_Wet' and 'MA_Dry'."));
}

// 노드 오류: 에셋 지정 없음·공급 없음·모르는 칸·맞지 않는 값·aggregate를 수 자리에 씀.
TEST(MaterialUserAggregate_NodeErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    AggregateSources sources;
    AddCommon(sources);
    {
        GraphFixture fixture(env);
        const Guid user = AddUser(fixture, Guid{}, "Roughness");
        EmitThroughUnlit(fixture, user, "RoughnessOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::MissingInput, user));
        CHECK(HasMessage(out, "Unspecified material aggregate."));
    }

    {
        GraphFixture fixture(env);
        const Guid user = AddUser(fixture, AbsentId, "Roughness");
        EmitThroughUnlit(fixture, user, "RoughnessOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::MissingInput, user));
        CHECK(HasMessage(out, "Material aggregate asset is not available"));
        CHECK(out.dependencies.IsEmpty());
    }

    {
        GraphFixture fixture(env);
        const Guid user = AddUser(fixture, WetId, "Bogus");
        fixture.Connect(AddConstant(fixture, 0.3f), "Result", user, "Bogus");
        EmitThroughUnlit(fixture, user, "BogusOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::InvalidProperty, user));
        CHECK(HasMessage(out, "Unknown material aggregate attribute 'Bogus'"));
    }

    {
        GraphFixture fixture(env);
        const Guid user = AddUser(fixture, WetId, "Roughness");
        fixture.Connect(fixture.Add("Material.SurfaceUnlit"), "Result", user, "Roughness");
        EmitThroughUnlit(fixture, user, "RoughnessOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::TypeMismatch, user));
        // 표면 형 이름은 Rocks 형 이름(LoweringTypeName)이다.
        CHECK(HasMessage(out, "Cannot construct a 'float' from a 'surface'."));
    }

    {
        GraphFixture fixture(env);
        const Guid user = AddUser(fixture, WetId, "Roughness");
        EmitThroughUnlit(fixture, user, "Result");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        CHECK(!out.succeeded);
        CHECK(HasMessagePrefix(out, "Material aggregate value cannot be used here"));
    }
}

// 배치 오류: 이름 없음·중복·기본값 범위(UInt 음수·uint32 넘음·NaN)·모르는 종류·중첩 참조 없음.
TEST(MaterialUserAggregate_LayoutErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto expect = [&](Span<const MaterialAggregateSnapshotAttribute> attributes,
                            StringView message) noexcept {
        const MaterialAggregateSnapshot snapshot{"MA_Bad", attributes};
        MaterialTranslation out(env.allocator);
        Guid node;
        const bool translated = TranslateLayout(env, WetId, snapshot, out, &node);
        return translated && !out.succeeded &&
               HasErrorAt(out, MaterialDiagnosticCode::InvalidProperty, node) &&
               HasMessage(out, message);
    };

    const MaterialAggregateSnapshotAttribute unnamed[] = {
        {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {}},
        {"", MaterialAggregateAttributeType::Float1, Guid{}, {}}};
    CHECK(expect(unnamed, "Material aggregate 'MA_Bad' has an attribute without a name"));

    const MaterialAggregateSnapshotAttribute duplicate[] = {
        {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {}},
        {"Roughness", MaterialAggregateAttributeType::Float3, Guid{}, {}}};
    CHECK(expect(duplicate, "Material aggregate 'MA_Bad' has duplicate attribute 'Roughness'"));

    const MaterialAggregateSnapshotAttribute negative[] = {
        {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {}},
        {"Count", MaterialAggregateAttributeType::UInt2, Guid{}, {1.0f, -1.0f, 0.0f, 0.0f}}};
    CHECK(expect(negative,
                 "Default value of attribute 'Count' in material aggregate 'MA_Bad' is out of "
                 "range"));

    const MaterialAggregateSnapshotAttribute huge[] = {
        {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {}},
        {"Count",
         MaterialAggregateAttributeType::UInt1,
         Guid{},
         {4294967296.0f, 0.0f, 0.0f, 0.0f}}};
    CHECK(expect(huge, "Default value of attribute 'Count' in material aggregate 'MA_Bad' is out "
                       "of range"));

    const float nan = QuietNan();
    const MaterialAggregateSnapshotAttribute notNumber[] = {
        {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {nan, 0.0f, 0.0f, 0.0f}}};
    CHECK(expect(notNumber, "Default value of attribute 'Roughness' in material aggregate "
                            "'MA_Bad' is out of range"));

    // 쓰지 않는 성분은 보지 않는다(Float1의 y는 NaN이어도 된다).
    const MaterialAggregateSnapshotAttribute unusedLane[] = {
        {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {0.5f, nan, 0.0f, 0.0f}}};
    {
        const MaterialAggregateSnapshot snapshot{"MA_Fine", unusedLane};
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateLayout(env, WetId, snapshot, out));
        CHECK(out.succeeded);
    }

    constexpr uint8 UnknownType = 99;
    const MaterialAggregateSnapshotAttribute unknown[] = {
        {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {}},
        {"Odd", static_cast<MaterialAggregateAttributeType>(UnknownType), Guid{}, {}}};
    CHECK(expect(unknown, "Attribute 'Odd' of material aggregate 'MA_Bad' has an unknown type"));

    const MaterialAggregateSnapshotAttribute noNested[] = {
        {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {}},
        {"Inner", MaterialAggregateAttributeType::Aggregate, Guid{}, {}}};
    CHECK(expect(noNested, "Attribute 'Inner' of material aggregate 'MA_Bad' has no aggregate"));
}

// 순환(자기·둘 사이)은 FunctionCycle, 중첩 깊이는 한도까지만 된다(넘으면 BudgetExceeded).
TEST(MaterialUserAggregate_CycleAndNesting) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    {
        const MaterialAggregateSnapshotAttribute attributes[] = {
            {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {}},
            {"Self", MaterialAggregateAttributeType::Aggregate, WetId, {}}};
        const MaterialAggregateSnapshot snapshot{"MA_Loop", attributes};
        MaterialTranslation out(env.allocator);
        Guid node;
        REQUIRE(TranslateLayout(env, WetId, snapshot, out, &node));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::FunctionCycle, node));
        CHECK(HasMessage(out, "Material aggregate 'MA_Loop' references itself"));
    }

    {
        const MaterialAggregateSnapshotAttribute first[] = {
            {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {}},
            {"Other", MaterialAggregateAttributeType::Aggregate, DryId, {}}};
        const MaterialAggregateSnapshotAttribute second[] = {
            {"Back", MaterialAggregateAttributeType::Aggregate, WetId, {}}};
        const MaterialAggregateSnapshot firstSnapshot{"MA_Ping", first};
        const MaterialAggregateSnapshot secondSnapshot{"MA_Pong", second};
        AggregateSources sources;
        sources.Add(WetId, firstSnapshot);
        sources.Add(DryId, secondSnapshot);
        GraphFixture fixture(env);
        const Guid user = AddUser(fixture, WetId, "Roughness");
        EmitThroughUnlit(fixture, user, "RoughnessOut");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWith(fixture, sources, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::FunctionCycle, user));
        CHECK(HasMessage(out, "Material aggregate 'MA_Ping' references itself"));
    }

    // 사슬: 0번이 1번을, … 마지막이 Roughness만 가진다(levels개 aggregate).
    const auto chain = [&](usize levels, MaterialTranslation& out, Guid& node) noexcept {
        MaterialAggregateSnapshotAttribute attributes[MaxSnapshots][2];
        MaterialAggregateSnapshot snapshots[MaxSnapshots];
        AggregateSources sources;
        for (usize index = 0; index < levels; ++index) {
            const bool last = index + 1 == levels;
            attributes[index][0] = {"Roughness",
                                    MaterialAggregateAttributeType::Float1,
                                    Guid{},
                                    {0.5f, 0.0f, 0.0f, 0.0f}};
            attributes[index][1] = {
                "Next", MaterialAggregateAttributeType::Aggregate, Guid{ChainHigh, index + 1}, {}};
            snapshots[index] = MaterialAggregateSnapshot{
                "MA_Chain",
                Span<const MaterialAggregateSnapshotAttribute>(attributes[index], last ? 1 : 2)};
            sources.Add(Guid{ChainHigh, index}, snapshots[index]);
        }

        GraphFixture fixture(env);
        node = AddUser(fixture, Guid{ChainHigh, 0}, "Roughness");
        EmitThroughUnlit(fixture, node, "RoughnessOut");
        return TranslateWith(fixture, sources, out);
    };

    Guid node;
    MaterialTranslation limit(env.allocator);
    REQUIRE(chain(NestingLimit, limit, node));
    CHECK(limit.succeeded);
    CHECK(limit.dependencies.Size() == NestingLimit);

    MaterialTranslation deep(env.allocator);
    REQUIRE(chain(NestingLimit + 1, deep, node));
    CHECK(HasOnlyErrorAt(deep, MaterialDiagnosticCode::BudgetExceeded, node));
    CHECK(HasMessage(deep, "Material aggregate nesting is too deep"));
}

} // namespace material_user_aggregate_tests_file
