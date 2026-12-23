#include "StateTreeBagTestSupport.h"
#include "StateTreeTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Execution/StateTreeObjectValueLink.h>
#include <StateTreeTestFixtures/TestContextObject.generated.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestContextValue.h>
#include <StateTreeTestFixtures/TestDerivedContextObject.generated.h>
#include <StateTreeTestFixtures/TestDerivedContextObject.h>
#include <StateTreeTestFixtures/TestLinkedObject.generated.h>
#include <StateTreeTestFixtures/TestLinkedObject.h>
#include <StateTreeTestFixtures/TestOtherValue.generated.h>
#include <StateTreeTestFixtures/TestOtherValue.h>

// 묶음 멤버와 객체 필드를 잇는 길의 시험이다(StateTree/Execution/StateTreeObjectValueLink.h —
// Docs/Design/StateTree 13.4절): 값의 종류마다 쓰기와 읽기, 형식 규칙, 다른 묶음의 거부.
namespace rocks::test {

namespace state_tree_object_value_link_tests_file {

namespace {

using state_tree_fixture::TestContextObject;
using state_tree_fixture::TestContextValue;
using state_tree_fixture::TestDerivedContextObject;
using state_tree_fixture::TestLinkedObject;
using state_tree_fixture::TestOtherValue;
using state_tree_parameter_test::BagMember;
using state_tree_parameter_test::MakeBag;
using Link = StateTreeObjectValueLink;
using Type = PropertyBagPropertyType;
using Container = PropertyBagContainerType;

struct Fixture {
    Fixture() noexcept : tree(scene.Tree(1)) {
        object = asset_test::Make<TestLinkedObject>(
            scene.registry, GeneratedType<TestLinkedObject>::Id(), tree, "Linked");
        auto acquired = scene.registry.Types().Acquire(GeneratedType<TestLinkedObject>::Id());
        ready = scene.registered && !object.IsNull() && acquired;
        if (ready) {
            type = Move(acquired.Value());
        }
    }

    TestLinkedObject& Target() noexcept {
        return *asset_test::Pointer<TestLinkedObject>(scene.registry, object);
    }

    template <usize N>
    bool Make(const BagMember (&members)[N], PropertyBag& out) noexcept {
        return MakeBag(scene.registry.Types(), scene.env.allocator, members, out);
    }

    Result<Link> To(const PropertyBag& bag, usize index) noexcept {
        return Link::ToObject(scene.registry, scene.access, type, bag, bag.Descs()[index]);
    }

    Result<Link> From(const PropertyBag& bag, usize index) noexcept {
        return Link::FromObject(scene.registry, scene.access, type, bag, bag.Descs()[index]);
    }

    Result<void> Write(const Link& link, const PropertyBag& bag) noexcept {
        return link.Write(scene.registry, scene.access, object, bag);
    }

    Result<void> Read(const Link& link, PropertyBag& bag) noexcept {
        return link.Read(scene.registry, scene.access, object, bag, scene.env.allocator);
    }

    // members[0] 하나인 묶음을 두 방향으로 이은 결과의 오류다. 두 방향이 다르면 None이다.
    ErrorCode ErrorOf(const BagMember& member) noexcept {
        const BagMember members[] = {member};
        PropertyBag bag;
        if (!Make(members, bag)) {
            return ErrorCode::None;
        }

        const auto to = To(bag, 0);
        const auto from = From(bag, 0);
        return !to && !from && to.Error() == from.Error() ? to.Error() : ErrorCode::None;
    }

    state_tree_test::TreeScene scene;
    ObjectHandle tree;
    ObjectHandle object;
    TypeLease type;
    bool ready = false;
};

} // namespace

// 수, struct, 배열을 객체에 쓰고 다시 읽는다.
TEST(StateTreeObjectValueLink_MovesValues) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const BagMember members[] = {{"count", Type::Int32},
                                 {"inner", Type::Struct, GeneratedType<TestContextValue>::Id()},
                                 {"counts", Type::Int32, TypeId{}, Container::Array}};
    PropertyBag bag;
    REQUIRE(fixture.Make(members, bag));
    TestContextValue inner;
    inner.value = 6;
    REQUIRE(bag.SetInt64("count", 5));
    REQUIRE(bag.SetStruct("inner", GeneratedType<TestContextValue>::Id(), &inner));
    TestLinkedObject& target = fixture.Target();
    REQUIRE(target.counts.TryPushBack(1));
    for (usize index = 0; index < 3; ++index) {
        auto link = fixture.To(bag, index);
        REQUIRE(link);
        CHECK(link.Value().Property() == bag.Descs()[index].id);
        CHECK(fixture.Write(link.Value(), bag));
    }

    CHECK(target.count == 5 && target.inner.value == 6);
    CHECK(target.counts.IsEmpty());

    target.count = 15;
    target.inner.value = 16;
    REQUIRE(target.counts.TryPushBack(17));
    for (usize index = 0; index < 3; ++index) {
        auto link = fixture.From(bag, index);
        REQUIRE(link);
        CHECK(fixture.Read(link.Value(), bag));
    }

    auto count = bag.GetInt64("count");
    CHECK(count && count.Value() == 15);
    const auto written = fixture.To(bag, 2);
    REQUIRE(written);
    target.counts.Clear();
    CHECK(fixture.Write(written.Value(), bag));
    CHECK(target.counts.Size() == 1 && target.counts[0] == 17);
}

// 종류를 바꾸지 않는다. 참조는 필드가 받는 클래스의 파생이면 된다.
TEST(StateTreeObjectValueLink_ChecksTypes) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CHECK(fixture.ErrorOf({"Count", Type::Int32}) == ErrorCode::NotFound);
    CHECK(fixture.ErrorOf({"count", Type::Int64}) == ErrorCode::TypeMismatch);
    CHECK(fixture.ErrorOf({"count", Type::Float32}) == ErrorCode::TypeMismatch);
    CHECK(fixture.ErrorOf({"count", Type::Int32, TypeId{}, Container::Array}) ==
          ErrorCode::TypeMismatch);
    CHECK(fixture.ErrorOf({"inner", Type::Struct, GeneratedType<TestOtherValue>::Id()}) ==
          ErrorCode::TypeMismatch);

    const BagMember derived[] = {
        {"peer", Type::Object, GeneratedType<TestDerivedContextObject>::Id()}};
    PropertyBag bag;
    REQUIRE(fixture.Make(derived, bag));
    CHECK(fixture.To(bag, 0));
    const auto back = fixture.From(bag, 0);
    CHECK(!back && back.Error() == ErrorCode::TypeMismatch);
}

// 다른 배치의 묶음과 반대 방향을 거부하고, 없는 객체는 그 오류다.
TEST(StateTreeObjectValueLink_RejectsOtherBags) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const BagMember members[] = {{"count", Type::Int32}};
    const BagMember wider[] = {{"count", Type::Int32}, {"extra", Type::Int32}};
    PropertyBag bag;
    PropertyBag other;
    REQUIRE(fixture.Make(members, bag) && fixture.Make(wider, other));
    auto to = fixture.To(bag, 0);
    auto from = fixture.From(bag, 0);
    REQUIRE(to && from);
    CHECK(fixture.Write(to.Value(), other).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.Write(from.Value(), bag).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.Read(to.Value(), bag).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.Read(from.Value(), other).Error() == ErrorCode::InvalidArgument);
    CHECK(!to.Value().Write(fixture.scene.registry, fixture.scene.access, {}, bag));
    CHECK(!from.Value().Read(fixture.scene.registry, fixture.scene.access, {}, bag,
                             fixture.scene.env.allocator));
}

} // namespace state_tree_object_value_link_tests_file

} // namespace rocks::test
