#include "InlineObjectTestSupport.h"

#include <AssetTestFixtures/TestAssets.generated.h>
#include <AssetTestFixtures/TestAssets.h>
#include <Base/Compiler.h>
#include <EditorBackend/InlineObjects/InlineObjectInitializers.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

// 속성 안에 객체를 만들고 비우는 명령의 시험이다(Docs/Design/RocksStrata/64-InlineObjects.ko.md
// 64.3절): 만들기와 바꾸기와 비우기의 되돌리기, 배열 원소와 struct 멤버와 Map 값, 안쪽의 안쪽,
// 거부, 초기화 함수, 원소 복제.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inline_object_command_tests_file {

using namespace rocks::inline_object_test;
using asset_fixture::TestScratch;
using editor::CommandIssue;
using editor::CommandStatus;
using editor::ContainerOp;
using editor::InlineObjectInitializer;
using editor::InlineObjectInitializerArgs;
using editor::InlineObjectInitializers;

namespace {

constexpr int32 FilledLevel = 7;
constexpr int32 DerivedFactor = 10;

// 부른 차례를 level에 남긴다: 기반은 1을 더하고 파생은 DerivedFactor를 곱한다.
Result<void> AddOne(const InlineObjectInitializerArgs& args) noexcept {
    return WithBorrow<InlinePart>(args.registry, args.object,
                                  [](InlinePart& value) noexcept {
                                      value.level += 1;
                                      return true;
                                  })
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> Multiply(const InlineObjectInitializerArgs& args) noexcept {
    return WithBorrow<InlinePart>(args.registry, args.object,
                                  [](InlinePart& value) noexcept {
                                      value.level *= DerivedFactor;
                                      return true;
                                  })
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> Refuse(const InlineObjectInitializerArgs&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace

TEST(InlineObjectCommand_CreateReplaceClearAndUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const usize before = scene.base.ObjectCount();

    const ObjectHandle heal = scene.Make<InlineHealPart>("part");
    REQUIRE(!heal.IsNull());
    CHECK(scene.IsNamed(heal, "InlineHealPart_0"));
    CHECK(scene.History().NextUndoTitle() == "Set Class");
    REQUIRE(scene.SetLevel(heal, FilledLevel));

    // 다른 클래스로 바꾸면 앞의 객체는 사라진다.
    const ObjectHandle damage = scene.Make<InlineDamagePart>("part");
    REQUIRE(!damage.IsNull());
    CHECK(!scene.base.IsAlive(heal));
    CHECK(scene.base.ObjectCount() == before + 1);

    // 되돌리기 한 번이 앞의 객체를 같은 handle과 값으로 되살린다.
    const PathStep steps[] = {{FieldIdOf<InlineOwnerAsset>("part")}};
    REQUIRE(scene.History().Undo());
    CHECK(scene.Read(scene.Owner(), steps) == heal);
    CHECK(scene.LevelOf(heal) == FilledLevel);
    CHECK(!scene.base.IsAlive(damage));
    REQUIRE(scene.History().Redo());
    CHECK(scene.Read(scene.Owner(), steps) == damage);
    CHECK(!scene.base.IsAlive(heal));

    REQUIRE(scene.Set(scene.Owner(), steps, TypeId{}).IsSuccess());
    CHECK(scene.Read(scene.Owner(), steps).IsNull());
    CHECK(scene.base.ObjectCount() == before);
    REQUIRE(scene.History().Undo());
    CHECK(scene.Read(scene.Owner(), steps) == damage);
}

TEST(InlineObjectCommand_SameClassMakesNewObject) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle first = scene.Make<InlineHealPart>("part");
    const ObjectHandle second = scene.Make<InlineHealPart>("part");
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    CHECK(second != first);
    CHECK(!scene.base.IsAlive(first));
}

TEST(InlineObjectCommand_StructMemberElementAndNested) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());

    const PathStep member[] = {{FieldIdOf<InlineOwnerAsset>("slot")},
                               {FieldIdOf<InlineSlot>("part")}};
    REQUIRE(scene.Set(scene.Owner(), member, IdOf<InlineHealPart>()).IsSuccess());
    const ObjectHandle inSlot = scene.Read(scene.Owner(), member);
    CHECK(scene.IsA(inSlot, IdOf<InlineHealPart>()));

    // 이름은 쓰지 않는 가장 작은 번호다.
    const ObjectHandle element = scene.MakeElement<InlineHealPart>(0);
    REQUIRE(!element.IsNull());
    CHECK(scene.IsNamed(element, "InlineHealPart_1"));

    // 안쪽 객체의 필드에도 만든다. Outer는 그 객체다.
    const PathStep child[] = {{FieldIdOf<InlinePart>("child")}};
    REQUIRE(scene.Set(element, child, IdOf<InlineDamagePart>()).IsSuccess());
    const ObjectHandle nested = scene.Read(element, child);
    REQUIRE(!nested.IsNull());
    auto outer = scene.Registry().GetOuter(scene.Access(), nested);
    REQUIRE(outer);
    CHECK(outer.Value() == element);

    // 원소를 지우면 그 안까지 사라지고, 되돌리면 모두 돌아온다.
    REQUIRE(scene.Edit(scene.Element(0), ContainerOp::Delete));
    CHECK(!scene.base.IsAlive(element));
    CHECK(!scene.base.IsAlive(nested));
    CHECK(scene.base.IsAlive(inSlot));
    REQUIRE(scene.History().Undo());
    CHECK(scene.base.IsAlive(nested));
    CHECK(scene.Read(element, child) == nested);
}

TEST(InlineObjectCommand_MapValue) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const Guid named = FieldIdOf<InlineOwnerAsset>("named");
    REQUIRE(scene.Edit(PathStep{named}, ContainerOp::Add));

    // 새 키는 0이다.
    const uint8 zero[sizeof(int32)] = {};
    const PathKey keys[] = {{.kind = ValueKind::Int32, .wire = zero}};
    const PathStep steps[] = {{.fieldId = named, .index = 0, .selector = PathSelector::Key}};
    const PropertyPath path{.steps = steps, .keys = keys};
    const ObjectHandle targets[] = {scene.Owner()};
    REQUIRE(
        scene.base.commands.SetInlineObject(scene.Header(), targets, path, IdOf<InlineHealPart>())
            .IsSuccess());
    FieldValue value(env.allocator);
    REQUIRE(PathRead(scene.Registry(), scene.Access(), scene.Owner(), path, value));
    const ObjectHandle made = value.reference;
    REQUIRE(!made.IsNull());

    REQUIRE(scene.Edit(PathStep{named}, ContainerOp::Clear));
    CHECK(!scene.base.IsAlive(made));
    REQUIRE(scene.History().Undo());
    CHECK(scene.base.IsAlive(made));
}

TEST(InlineObjectCommand_Refusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const usize before = scene.base.ObjectCount();
    const PathStep part[] = {{FieldIdOf<InlineOwnerAsset>("part")}};

    // 만들 수 없는 클래스다: 추상, 숨긴 것, 에셋, Actor, 다른 기반, Within이 맞지 않는 것.
    const TypeId refused[] = {IdOf<InlinePart>(),        IdOf<InlineHiddenPart>(),
                              IdOf<InlineOwnerAsset>(),  IdOf<Actor>(),
                              IdOf<EditableSubobject>(), IdOf<InlineNestedPart>()};
    for (const TypeId type : refused) {
        const auto result = scene.Set(scene.Owner(), part, type);
        CHECK(result.status == CommandStatus::Rejected);
        CHECK(result.issue == CommandIssue::InvalidValue);
    }

    // 필드 필터에 맞지 않는 클래스다.
    const PathStep heal[] = {{FieldIdOf<InlineOwnerAsset>("heal")}};
    CHECK(scene.Set(scene.Owner(), heal, IdOf<InlineDamagePart>()).issue ==
          CommandIssue::InvalidValue);

    // 만들지 않고 고르는 필드와 배열 자체다.
    const PathStep chosen[] = {{FieldIdOf<InlineOwnerAsset>("chosen")}};
    CHECK(scene.Set(scene.Owner(), chosen, IdOf<InlineHealPart>()).issue ==
          CommandIssue::TypeMismatch);
    const PathStep parts[] = {{FieldIdOf<InlineOwnerAsset>("parts")}};
    CHECK(scene.Set(scene.Owner(), parts, IdOf<InlineHealPart>()).issue ==
          CommandIssue::TypeMismatch);

    // 없는 원소다.
    const PathStep missing[] = {scene.Element(0)};
    CHECK(scene.Set(scene.Owner(), missing, IdOf<InlineHealPart>()).issue ==
          CommandIssue::InvalidValue);

    // 비울 수 없는 필드다.
    REQUIRE(!scene.Make<InlineHealPart>("kept").IsNull());
    const PathStep kept[] = {{FieldIdOf<InlineOwnerAsset>("kept")}};
    CHECK(scene.Set(scene.Owner(), kept, TypeId{}).issue == CommandIssue::InvalidValue);
    CHECK(scene.base.ObjectCount() == before + 1);
}

TEST(InlineObjectCommand_WithinAllowsMatchingOuter) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle damage = scene.Make<InlineDamagePart>("part");
    REQUIRE(!damage.IsNull());
    const PathStep child[] = {{FieldIdOf<InlinePart>("child")}};
    CHECK(scene.Set(damage, child, IdOf<InlineNestedPart>()).IsSuccess());
}

TEST(InlineObjectCommand_SetPropertyTakesOnlyOwnObjects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.Make<InlineHealPart>("part");
    const ObjectHandle element = scene.MakeElement<InlineHealPart>(0);
    REQUIRE(!part.IsNull());
    REQUIRE(!element.IsNull());

    const ObjectHandle owners[] = {scene.Owner()};
    const PathStep steps[] = {{FieldIdOf<InlineOwnerAsset>("part")}};
    FieldValue value(env.allocator);
    value.kind = ValueKind::ObjectReference;
    value.present = true;

    // 같은 에셋 안이라도 다른 객체의 것은 받지 않는다.
    const PathStep child[] = {{FieldIdOf<InlinePart>("child")}};
    REQUIRE(scene.Set(element, child, IdOf<InlineHealPart>()).IsSuccess());
    value.reference = scene.Read(element, child);
    CHECK(scene.base.commands
              .SetProperty(scene.Header(), owners, PropertyPath{.steps = steps}, value, nullptr)
              .issue == CommandIssue::InvalidValue);

    // 대상 안의 객체는 받고, 가리키지 않게 된 객체는 지운다.
    value.reference = element;
    REQUIRE(scene.base.commands
                .SetProperty(scene.Header(), owners, PropertyPath{.steps = steps}, value, nullptr)
                .IsSuccess());
    CHECK(!scene.base.IsAlive(part));

    // 아직 part가 가리키므로 원소를 지워도 객체는 남는다.
    REQUIRE(scene.Edit(scene.Element(0), ContainerOp::Delete));
    CHECK(scene.base.IsAlive(element));
}

TEST(InlineObjectCommand_Initializers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    InlineObjectInitializers initializers(env.allocator);
    auto derived = initializers.Register(IdOf<InlineStrongHealPart>(),
                                         InlineObjectInitializer::CreateStatic(&Multiply));
    auto base =
        initializers.Register(IdOf<InlinePart>(), InlineObjectInitializer::CreateStatic(&AddOne));
    REQUIRE(derived);
    REQUIRE(base);
    CHECK(ErrorOf(initializers.Register(IdOf<InlinePart>(),
                                        InlineObjectInitializer::CreateStatic(&AddOne))) ==
          ErrorCode::AlreadyExists);
    scene.base.editing->SetInlineObjectInitializers(&initializers);

    // 기반부터 부른다: (0 + 1) * 10.
    const ObjectHandle part = scene.Make<InlineStrongHealPart>("part");
    REQUIRE(!part.IsNull());
    CHECK(scene.LevelOf(part) == DerivedFactor);

    // 함수가 실패하면 아무것도 바뀌지 않는다.
    initializers.Unregister(base.Value());
    REQUIRE(initializers.Register(IdOf<InlineDamagePart>(),
                                  InlineObjectInitializer::CreateStatic(&Refuse)));
    const usize before = scene.base.ObjectCount();
    const PathStep steps[] = {{FieldIdOf<InlineOwnerAsset>("part")}};
    const auto failed = scene.Set(scene.Owner(), steps, IdOf<InlineDamagePart>());
    CHECK(failed.status == CommandStatus::Failed);
    CHECK(failed.error == ErrorCode::Unsupported);
    CHECK(scene.base.ObjectCount() == before);
    CHECK(scene.Read(scene.Owner(), steps) == part);
    CHECK(!scene.History().IsOpen());

    // 바깥 Transaction 안이면 바깥의 일은 남는다.
    ObjectHandle kept{};
    REQUIRE(scene.base.Transact("Outer", [&](uint64) noexcept {
        kept = scene.Make<InlineHealPart>("kept");
        return !scene.Set(scene.Owner(), steps, IdOf<InlineDamagePart>()).IsSuccess();
    }));
    CHECK(scene.base.IsAlive(kept));
    CHECK(scene.base.ObjectCount() == before + 1);
    scene.base.editing->SetInlineObjectInitializers(nullptr);
}

TEST(InlineObjectCommand_DuplicateElementCopiesObject) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle source = scene.MakeElement<InlineHealPart>(0);
    REQUIRE(!source.IsNull());
    const PathStep child[] = {{FieldIdOf<InlinePart>("child")}};
    REQUIRE(scene.Set(source, child, IdOf<InlineDamagePart>()).IsSuccess());
    const ObjectHandle inner = scene.Read(source, child);
    REQUIRE(scene.SetLevel(source, FilledLevel));
    // 사본 안의 참조는 사본을 가리킨다.
    REQUIRE(scene.Link(source, inner));

    REQUIRE(scene.Edit(scene.Element(0), ContainerOp::Duplicate));
    REQUIRE(scene.ElementCount() == 2);
    const PathStep second[] = {scene.Element(1)};
    const ObjectHandle copy = scene.Read(scene.Owner(), second);
    REQUIRE(!copy.IsNull());
    CHECK(copy != source);
    CHECK(scene.LevelOf(copy) == FilledLevel);
    const ObjectHandle copiedInner = scene.Read(copy, child);
    CHECK(!copiedInner.IsNull());
    CHECK(copiedInner != inner);
    const PathStep sibling[] = {{FieldIdOf<InlinePart>("sibling")}};
    CHECK(scene.Read(copy, sibling) == copiedInner);

    REQUIRE(scene.History().Undo());
    CHECK(scene.ElementCount() == 1);
    CHECK(!scene.base.IsAlive(copy));
    REQUIRE(scene.History().Redo());
    CHECK(scene.Read(scene.Owner(), second) == copy);

    // 빈 원소는 빈 원소로 복제한다.
    REQUIRE(scene.AddElement());
    REQUIRE(scene.Edit(scene.Element(2), ContainerOp::Duplicate));
    const PathStep last[] = {scene.Element(3)};
    CHECK(scene.Read(scene.Owner(), last).IsNull());
}

// 사본을 만들지 못한 복제는 기록을 남기지 않고 다시 실행 목록도 지우지 않는다.
TEST(InlineObjectCommand_FailedDuplicateLeavesNoRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    REQUIRE(!scene.MakeElement<InlineHealPart>(0).IsNull());
    REQUIRE(!scene.Make<InlineDamagePart>("part").IsNull());
    REQUIRE(scene.History().Undo());
    REQUIRE(scene.History().CanRedo().allowed);

    InlineObjectInitializers initializers(env.allocator);
    REQUIRE(initializers.Register(IdOf<InlineHealPart>(),
                                  InlineObjectInitializer::CreateStatic(&Refuse)));
    scene.base.editing->SetInlineObjectInitializers(&initializers);
    const usize before = scene.base.ObjectCount();
    CHECK(!scene.Edit(scene.Element(0), ContainerOp::Duplicate));
    CHECK(scene.ElementCount() == 1);
    CHECK(scene.base.ObjectCount() == before);
    CHECK(!scene.History().IsOpen());
    CHECK(scene.History().CanRedo().allowed);
    scene.base.editing->SetInlineObjectInitializers(nullptr);
}

TEST(InlineObjectCommand_StaticArrayElement) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const Guid pair = FieldIdOf<InlineOwnerAsset>("pair");
    const PathStep second[] = {{.fieldId = pair, .index = 1, .selector = PathSelector::Index}};
    REQUIRE(scene.Set(scene.Owner(), second, IdOf<InlineHealPart>()).IsSuccess());
    const ObjectHandle made = scene.Read(scene.Owner(), second);
    CHECK(scene.base.IsAlive(made));
    REQUIRE(scene.Set(scene.Owner(), second, TypeId{}).IsSuccess());
    CHECK(!scene.base.IsAlive(made));

    // 배열 전체는 객체 하나의 자리가 아니다.
    const PathStep whole[] = {{pair}};
    CHECK(scene.Set(scene.Owner(), whole, IdOf<InlineHealPart>()).status ==
          CommandStatus::Rejected);
}

TEST(InlineObjectCommand_SeveralTargets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InlineScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle first = scene.MakeElement<InlineHealPart>(0);
    const ObjectHandle second = scene.MakeElement<InlineDamagePart>(1);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    const ObjectHandle targets[] = {first, second};
    const PathStep child[] = {{FieldIdOf<InlinePart>("child")}};
    REQUIRE(scene.base.commands
                .SetInlineObject(scene.Header(), targets, PropertyPath{.steps = child},
                                 IdOf<InlineHealPart>())
                .IsSuccess());
    const ObjectHandle inFirst = scene.Read(first, child);
    const ObjectHandle inSecond = scene.Read(second, child);
    CHECK(!inFirst.IsNull());
    CHECK(!inSecond.IsNull());
    CHECK(inFirst != inSecond);
    REQUIRE(scene.History().Undo());
    CHECK(scene.Read(first, child).IsNull());
    CHECK(scene.Read(second, child).IsNull());

    // 한 대상에라도 만들 수 없으면 아무것도 만들지 않는다(첫 대상은 InlineDamagePart가 아니다).
    const usize before = scene.base.ObjectCount();
    const auto refused = scene.base.commands.SetInlineObject(
        scene.Header(), targets, PropertyPath{.steps = child}, IdOf<InlineNestedPart>());
    CHECK(refused.issue == CommandIssue::InvalidValue);
    CHECK(refused.targetIndex == 0);
    CHECK(scene.base.ObjectCount() == before);
}

} // namespace inline_object_command_tests_file

#endif
