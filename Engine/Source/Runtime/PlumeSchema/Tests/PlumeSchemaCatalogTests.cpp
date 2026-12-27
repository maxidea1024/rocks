#include "PlumeSchemaTestEnv.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>

#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeOpTable.h>
#include <PlumeSchema/PlumePinType.h>

// PU3b 등록·연산 표·핀 타입 표·기본 노드 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.11.1·6.11.4·6.11.5·6.11.6절).
namespace plume_schema_catalog_tests_file {

using namespace rocks;
using namespace plume_schema_test_env;

namespace {

// 6.11.6절 범주별 연산 수다(PlumeOpCategory 순서).
constexpr uint32 ExpectedOpsPerCategory[PlumeOpCategoryCount] = {74, 9, 5, 9, 1, 2};

StringView PinTypeName(const PlumeSchemaEnv& env, nodegraph::PinTypeId type) noexcept {
    return env.catalog.PinTypes().types[type].name;
}

} // namespace

TEST(PlumeSchema_RegisterAllKinds) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    CHECK(env.catalog.IsRegistered());
    CHECK(env.catalog.Domain() == env.Intern("Plume"));
    CHECK(env.registry.FindSchema(env.catalog.Domain()) == &env.catalog.Schema());
    for (uint32 index = 0; index < PlumeNodeKindCount; ++index) {
        const auto kind = static_cast<PlumeNodeKind>(index);
        const Name type = env.catalog.TypeName(kind);
        CHECK(type == env.Intern(PlumeNodeTypeName(kind)));
        const nodegraph::RegisteredNodeType* registered =
            env.registry.FindNodeType(env.catalog.Domain(), type);
        REQUIRE(registered != nullptr);
        CHECK(registered->domain == env.catalog.Domain());
        const nodegraph::NodeTypeDescriptor* descriptor = &registered->descriptor;
        CHECK(descriptor->schemaVersion == 1);
        PlumeNodeKind found = PlumeNodeKind::Input;
        CHECK(env.catalog.FindKind(type, found));
        CHECK(found == kind);
        // 출력 노드만 지우거나 복제하지 못하고, 나머지는 비활성을 쓸 수 있다.
        if (kind == PlumeNodeKind::Output) {
            CHECK(descriptor->capabilities == nodegraph::NodeCapabilities::None);
        } else {
            CHECK(nodegraph::HasCapability(descriptor->capabilities,
                                           nodegraph::NodeCapabilities::AllowDisable));
            CHECK(nodegraph::HasCapability(descriptor->capabilities,
                                           nodegraph::NodeCapabilities::CanDelete));
        }

        // 자동 변환만 속성이 없다(NodeGraph 변환 노드 규칙).
        CHECK((descriptor->propertiesStruct == Guid{}) == (kind == PlumeNodeKind::AutoConvert));
    }

    PlumeNodeKind unused = PlumeNodeKind::Input;
    CHECK(!env.catalog.FindKind(env.Intern("Plume.Unknown"), unused));
    CHECK(!env.catalog.FindKind(Name(), unused));
    CHECK(PlumeNodeTypeName(static_cast<PlumeNodeKind>(PlumeNodeKindCount)).IsEmpty());
}

TEST(PlumeSchema_RegisterTwiceAndReregister) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    auto again = env.catalog.Register(env.registry, ModuleLease());
    REQUIRE(!again);
    CHECK(again.Error() == ErrorCode::AlreadyExists);
    // 다른 catalog가 같은 도메인을 등록하면 registry가 거부하고 남는 것이 없다.
    PlumeSchemaCatalog second(env.allocator);
    auto duplicate = second.Register(env.registry, ModuleLease());
    REQUIRE(!duplicate);
    CHECK(duplicate.Error() == ErrorCode::AlreadyExists);
    CHECK(!second.IsRegistered());
    CHECK(second.TypeName(PlumeNodeKind::Op).IsNone());
    CHECK(second.PinTypes().Count() == 0);
    auto missing = second.Unregister(env.registry);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);

    REQUIRE(env.catalog.Unregister(env.registry));
    CHECK(!env.catalog.IsRegistered());
    CHECK(env.registry.FindSchema(env.Intern("Plume")) == nullptr);
    CHECK(env.registry.FindNodeType(env.Intern("Plume"), env.Intern("Plume.Op")) == nullptr);
    REQUIRE(env.catalog.Register(env.registry, ModuleLease()));
    CHECK(env.registry.FindNodeType(env.catalog.Domain(), env.Intern("Plume.Op")) != nullptr);
}

TEST(PlumeSchema_PinTypeIds) {
    CHECK(PlumeStaticPinTypeOffset == 4352);
    CHECK(PlumePinTypeCount == 8704);
    CHECK(PlumePinType(PlumeTypes::Float, false) == PlumeTypes::Float.value);
    CHECK(PlumePinType(PlumeTypes::Bool, true) == PlumeTypes::Bool.value + 4352);
    CHECK(PlumePinType(PlumeTypeId{}, false) == 0);
    CHECK(PlumePinType(PlumeTypeId{PlumeStaticPinTypeOffset}, false) == 0);

    const PlumeTypeId builtins[] = {PlumeTypes::Float, PlumeTypes::Int, PlumeTypes::Bool,
                                    PlumeTypes::ParameterMap, PlumeTypes::Texture};
    for (const PlumeTypeId type : builtins) {
        for (const bool isStatic : {false, true}) {
            const PlumePinTypeRef ref = PlumePinTypeOf(PlumePinType(type, isStatic));
            CHECK(ref.type == type);
            CHECK(ref.isStatic == isStatic);
        }
    }

    CHECK(!PlumePinTypeOf(0).type.IsValid());
    CHECK(!PlumePinTypeOf(PlumeStaticPinTypeOffset).type.IsValid());
    CHECK(!PlumePinTypeOf(PlumePinTypeCount).type.IsValid());
    CHECK(!PlumePinTypeOf(nodegraph::UnresolvedPinType).type.IsValid());

    // 정적이 될 수 있는 타입은 bool·int·enum뿐이다.
    const PlumeEnumValue values[] = {{"Low", 0}, {"High", 1}};
    auto level = PlumeTypeRegistry::RegisterEnum("PlumeSchemaTestLevel", values);
    REQUIRE(level);
    CHECK(PlumeCanBeStatic(PlumeTypes::Bool));
    CHECK(PlumeCanBeStatic(PlumeTypes::Int));
    CHECK(PlumeCanBeStatic(level.Value()));
    CHECK(!PlumeCanBeStatic(PlumeTypes::Float));
    CHECK(!PlumeCanBeStatic(PlumeTypes::Vec3));
    CHECK(!PlumeCanBeStatic(PlumeTypeId{PlumeTypes::FirstUserId + PlumeTypes::MaxUserTypes - 1}));
    CHECK(PlumeIsKnownPinType({level.Value(), true}));
    CHECK(!PlumeIsKnownPinType({PlumeTypes::Float, true}));
    CHECK(!PlumeIsKnownPinType(
        {PlumeTypeId{PlumeTypes::FirstUserId + PlumeTypes::MaxUserTypes - 1}, false}));
}

TEST(PlumeSchema_PinTypeTableNames) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    REQUIRE(env.catalog.PinTypes().Count() == PlumePinTypeCount);
    CHECK(PinTypeName(env, 0) == "none");
    CHECK(PinTypeName(env, PlumeTypes::Float.value) == "float");
    CHECK(PinTypeName(env, PlumeTypes::ParameterMap.value) == "parameterMap");
    CHECK(PinTypeName(env, PlumeTypes::BuiltinCount + 1) == "unused#27");
    CHECK(PinTypeName(env, PlumeTypes::FirstUserId) == "user#256");
    CHECK(PinTypeName(env, PlumeStaticPinTypeOffset) == "unused#4352");
    CHECK(PinTypeName(env, PlumePinType(PlumeTypes::Bool, true)) == "static bool");
    CHECK(PinTypeName(env, PlumePinType(PlumeTypes::Int, true)) == "static int");
    CHECK(PinTypeName(env, PlumeStaticPinTypeOffset + PlumeTypes::Float.value) == "unused#4353");
    CHECK(PinTypeName(env, PlumeStaticPinTypeOffset + PlumeTypes::FirstUserId) ==
          "static user#256");
    CHECK(PinTypeName(env, PlumePinTypeCount - 1) == "static user#4351");

    // 표 이름은 모두 서로 다르다(진단·dump에서 자리를 가린다). 정렬해 이웃끼리 본다.
    const Span<const nodegraph::PinTypeInfo> types = env.catalog.PinTypes().types;
    Array<StringView> sorted(env.allocator);
    REQUIRE(sorted.TryReserve(types.Size()));
    for (const nodegraph::PinTypeInfo& info : types) {
        REQUIRE(sorted.TryPushBack(info.name));
    }

    algo::Sort(sorted.View(), [](StringView left, StringView right) noexcept {
        return StringView::CompareBytes(left, right) < 0;
    });
    usize duplicates = 0;
    for (usize index = 1; index < sorted.Size(); ++index) {
        duplicates += sorted[index] == sorted[index - 1] ? 1 : 0;
    }

    CHECK(duplicates == 0);
}

TEST(PlumeSchema_OpTable) {
    const Span<const PlumeOp> ops = PlumeOps();
    REQUIRE(ops.Size() == PlumeOpCount);
    CHECK(PlumeOpCount == 100);
    uint32 perCategory[PlumeOpCategoryCount] = {};
    for (usize index = 0; index < ops.Size(); ++index) {
        ++perCategory[static_cast<uint32>(ops[index].category)];
        CHECK(!ops[index].name.IsEmpty());
        CHECK(!ops[index].displayName.IsEmpty());
        CHECK(FindPlumeOp(ops[index].name) == &ops[index]);
        for (usize other = 0; other < index; ++other) {
            CHECK(ops[index].name != ops[other].name);
        }
    }

    for (uint32 category = 0; category < PlumeOpCategoryCount; ++category) {
        CHECK(perCategory[category] == ExpectedOpsPerCategory[category]);
    }

    // UE 순서의 앞뒤 표본.
    CHECK(ops[0].name == "Numeric::Add");
    CHECK(ops[0].compactName == "+");
    CHECK(ops[0].supportsAddedInputs);
    CHECK(ops[0].addedInputType == PlumeTypes::GenericNumeric);
    CHECK(ops[2].name == "Numeric::Mul");
    CHECK(ops[2].compactName == "\xC3\x97");
    CHECK(ops[ops.Size() - 1].name == "Util::SpawnInterpolation");
    CHECK(ops[ops.Size() - 2].name == "Util::ExecIndex");
    CHECK(FindPlumeOp("Numeric::Nope") == nullptr);
    CHECK(FindPlumeOp("") == nullptr);

    const PlumeOp* lerp = FindPlumeOp("Numeric::Lerp");
    REQUIRE(lerp != nullptr);
    CHECK(lerp->inputs.Size() == 3);
    CHECK(lerp->outputs.Size() == 1);
    CHECK(lerp->showPinNamesInCompactMode);
    const PlumeOp* div = FindPlumeOp("Numeric::Div");
    REQUIRE(div != nullptr);
    CHECK(!div->supportsAddedInputs);
    CHECK(div->supportsStaticResolution);

    // 기본값·짧은 이름 표본(UE 문자열 — 행렬 기본값은 공백을 뺀 단위 행렬).
    CHECK(lerp->inputs[1].defaultValue == "1.0");
    CHECK(lerp->compactName == "Lerp");
    const PlumeOp* transpose = FindPlumeOp("Matrix::Transpose");
    REQUIRE(transpose != nullptr);
    CHECK(transpose->inputs[0].defaultValue ==
          "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0");
    const PlumeOp* madd = FindPlumeOp("Numeric::Madd");
    REQUIRE(madd != nullptr);
    CHECK(madd->compactName == "(A\xC3\x97"
                               "B)+C");
    const PlumeOp* twoPi = FindPlumeOp("Numeric::TWO_PI");
    REQUIRE(twoPi != nullptr);
    CHECK(twoPi->compactName == "2 \xCF\x80");
    const PlumeOp* less = FindPlumeOp("Numeric::CmpLT");
    REQUIRE(less != nullptr);
    CHECK(less->compactName == "<");
    usize compact = 0;
    for (const PlumeOp& op : ops) {
        compact += op.compactName.IsEmpty() ? 0 : 1;
    }

    CHECK(compact == 57);
}

TEST(PlumeSchema_DefaultNodes) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    nodegraph::SeededGraphIdSource ids(PlumeSchemaNodeIdHigh, PlumeSchemaMainGraphId);
    nodegraph::GraphCommandList commands(env.allocator);
    REQUIRE(env.catalog.Schema().CreateDefaultNodes(nodegraph::GraphRole::Main, 0,
                                                    PlumeSchemaMainGraphId, ids, commands));
    REQUIRE(commands.Size() == 1);
    const nodegraph::GraphCommand& command = commands.View()[0];
    CHECK(command.kind == nodegraph::GraphCommandKind::AddNode);
    CHECK(command.nodeData.type == env.Intern("Plume.Output"));
    CHECK(command.nodeData.typeSchemaVersion == 1);
    CHECK(command.nodeData.properties.bytes.IsEmpty());

    nodegraph::GraphCommandList collapsed(env.allocator);
    REQUIRE(env.catalog.Schema().CreateDefaultNodes(nodegraph::GraphRole::Collapsed, 0,
                                                    PlumeSchemaMainGraphId, ids, collapsed));
    CHECK(collapsed.Size() == 0);

    // 빈 속성 출력 노드는 모듈 역할이라 입력 Source 하나다.
    PlumeSchemaDocument doc(env);
    const Guid output = doc.Add(PlumeNodeKind::Output);
    REQUIRE(doc.ready);
    nodegraph::PinList pins(env.allocator);
    REQUIRE(doc.Pins(output, pins));
    REQUIRE(pins.Size() == 1);
    CHECK(pins.View()[0].key == env.Intern("Source"));
    CHECK(pins.View()[0].type == PlumePinType(PlumeTypes::ParameterMap, false));

    // 사유 문구.
    const nodegraph::GraphSchema& schema = env.catalog.Schema();
    CHECK(schema.ConnectReasonMessage(static_cast<uint32>(PlumeConnectReason::TypeMismatch)) ==
          "The pin types are not compatible.");
    CHECK(schema.ConnectReasonMessage(static_cast<uint32>(PlumeConnectReason::NotConnectable)) ==
          "This pin does not accept connections.");
    CHECK(schema.ConnectReasonMessage(0).IsEmpty());
    CHECK(schema.ConnectReasonMessage(99).IsEmpty());
}

} // namespace plume_schema_catalog_tests_file
