#include "../Private/StateTreeCopyRules.h"
#include "../Private/StateTreeCopyValues.h"
#include "StateTreeBindingTestSupport.h"
#include "StateTreeBagTestSupport.h"

#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/ValueLocation.h>
#include <StateTree/StateTreeCompactParameters.generated.h>
#include <StateTreeTestFixtures/TestContextEnum.generated.h>
#include <StateTreeTestFixtures/TestContextEnum.h>
#include <StateTreeTestFixtures/TestContextObject.generated.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestDerivedContextObject.generated.h>
#include <TestSupport/NFailAllocator.h>

// 매개변수 묶음이 낀 복사의 종류 판정과 값 쓰기 시험이다(Docs/Design/StateTree 8.2·8.8절, SR2c1):
// 묶음 → C++ 멤버, C++ 멤버 → 묶음, 묶음 → 묶음. 복사 함수를 바로 부른다(묶음이 binding root가 되는
// 것은 SR2c2부터다).
namespace rocks::test {

namespace state_tree_copy_values_tests_file {

namespace {

using state_tree_fixture::BindingValues;
using state_tree_fixture::TestContextEnum;
using state_tree_fixture::TestContextObject;
using state_tree_fixture::TestContextValue;
using state_tree_fixture::TestDerivedContextObject;
using state_tree_parameter_test::BagIdHigh;
using state_tree_parameter_test::BagMember;
using state_tree_parameter_test::MakeBag;
using state_tree_test::TreeScene;
using Kind = StateTreeCopyKind;

// 복사 한쪽이다: struct 값 하나와 그 멤버 하나의 값 자리.
struct Side {
    TypeRegistry* types = nullptr;
    void* memory = nullptr;
    ValueLocation location;

    StateTreeCopyEnd End() const noexcept {
        StateTreeCopyEnd end;
        end.ops = location.Ops();
        end.slotAccess = location.SlotAccess();
        end.erasedCopy = location.ErasedCopy();
        end.elementAddress = location.ElementAddress();
        end.elementOps = location.ElementOps();
        end.elementSlotAccess = location.ElementSlotAccess();
        end.arrayResize = location.ArrayResize();
        end.readBit = location.ReadBit();
        end.writeBit = location.WriteBit();
        return end;
    }

    void* Value() const noexcept {
        return ResolveValueSteps(location.Steps(), memory);
    }
};

bool Resolve(TypeRegistry& types, const TypeLease& root, void* memory, Guid field,
             Side& out) noexcept {
    const PathStep steps[] = {PathStep{field}};
    out.types = &types;
    out.memory = memory;
    return ResolveValueLocation(types, root, PropertyPath{Span<const PathStep>(steps)},
                                Span<const TypeId>(), out.location)
        .IsOk();
}

// BindingValues 값의 name 멤버다.
bool Member(TreeScene& scene, BindingValues& values, StringView name, Side& out) noexcept {
    auto root = scene.registry.Types().AcquireValueType(GeneratedType<BindingValues>::Id(),
                                                        TypeKind::Struct);
    return root && Resolve(scene.registry.Types(), root.Value(), &values,
                           state_tree_binding_test::ValuesField(scene, name), out);
}

// 묶음의 name 멤버다.
bool Member(TreeScene& scene, PropertyBag& bag, StringView name, Side& out) noexcept {
    const usize index = bag.Layout()->FindByName(name);
    return index != PropertyBagLayout::NoProperty &&
           Resolve(scene.registry.Types(), bag.StructType(), bag.Data(),
                   bag.Layout()->Descs()[index].id, out);
}

StateTreeCopyRules::Decision Decide(const Side& from, const Side& to) noexcept {
    return StateTreeCopyRules::Decide(*from.types,
                                      StateTreeCopyRules::EndTypeOf(*from.types, from.location),
                                      StateTreeCopyRules::EndTypeOf(*to.types, to.location));
}

Result<void> CopyWith(const StateTreeCopyRules::Decision& decision, const Side& from,
                      const Side& to, Allocator& allocator) noexcept {
    StateTreePropertyCopy copy;
    copy.kind = decision.kind;
    copy.promoteFrom = decision.promoteFrom;
    copy.promoteTo = decision.promoteTo;
    return StateTreeCopyValues::Copy(copy, from.End(), from.Value(), to.End(), to.Value(),
                                     allocator);
}

// from.fromName → to.toName 복사가 kind로 판정되고 성공하는지다.
template <class From, class To>
bool Copies(TreeScene& scene, From& from, StringView fromName, To& to, StringView toName,
            Kind kind) noexcept {
    Side source;
    Side target;
    if (!Member(scene, from, fromName, source) || !Member(scene, to, toName, target)) {
        return false;
    }

    const StateTreeCopyRules::Decision decision = Decide(source, target);
    return decision.compatible && decision.kind == kind &&
           CopyWith(decision, source, target, scene.env.allocator).IsOk();
}

template <class From, class To>
bool Incompatible(TreeScene& scene, From& from, StringView fromName, To& to,
                  StringView toName) noexcept {
    Side source;
    Side target;
    return Member(scene, from, fromName, source) && Member(scene, to, toName, target) &&
           !Decide(source, target).compatible;
}

} // namespace

// 단일 값: 같은 형식·승격·강등 포화·enum·struct·참조 파생을 두 방향으로 옮긴다.
TEST(StateTreeCopyValues_BagSingleValues) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.env.allocator;
    TypeRegistry& types = scene.registry.Types();
    const TypeId mode = GeneratedType<TestContextEnum>::Id();
    const TypeId inner = GeneratedType<TestContextValue>::Id();
    const BagMember members[] = {
        {"Count", PropertyBagPropertyType::Int32},
        {"Small", PropertyBagPropertyType::UInt8},
        {"Precise", PropertyBagPropertyType::Float64},
        {"Flag", PropertyBagPropertyType::Bool},
        {"Mode", PropertyBagPropertyType::Enum, mode},
        {"Inner", PropertyBagPropertyType::Struct, inner},
        {"Owner", PropertyBagPropertyType::Object, GeneratedType<TestContextObject>::Id()},
        {"Derived", PropertyBagPropertyType::Object, GeneratedType<TestDerivedContextObject>::Id()},
        {"Soft", PropertyBagPropertyType::SoftObject, GeneratedType<TestContextObject>::Id()},
        {"Kind", PropertyBagPropertyType::Class, GeneratedType<TestContextObject>::Id()},
        {"DerivedKind", PropertyBagPropertyType::Class,
         GeneratedType<TestDerivedContextObject>::Id()}};
    {
        PropertyBag bag;
        REQUIRE(MakeBag(types, allocator, members, bag));
        BindingValues values(allocator);

        // 묶음 → C++ 멤버.
        REQUIRE(bag.SetInt64("Count", -12));
        CHECK(Copies(scene, bag, "Count", values, "count", Kind::Plain));
        CHECK(values.count == -12);
        CHECK(Copies(scene, bag, "Count", values, "wide", Kind::Promote));
        CHECK(values.wide == -12);
        CHECK(Copies(scene, bag, "Count", values, "precise", Kind::Promote));
        CHECK(values.precise == -12.0);
        REQUIRE(bag.SetBool("Flag", true));
        CHECK(Copies(scene, bag, "Flag", values, "ready", Kind::Bit));
        CHECK(values.ready == 1);
        REQUIRE(bag.SetEnum("Mode", mode, static_cast<int64>(TestContextEnum::Second)));
        CHECK(Copies(scene, bag, "Mode", values, "mode", Kind::Plain));
        CHECK(values.mode == TestContextEnum::Second);
        CHECK(Copies(scene, bag, "Mode", values, "small", Kind::Plain));
        CHECK(values.small == 1);
        TestContextValue stored;
        stored.value = 31;
        REQUIRE(bag.SetStruct("Inner", inner, &stored));
        CHECK(Copies(scene, bag, "Inner", values, "inner", Kind::Complex));
        CHECK(values.inner.value == 31);

        // C++ 멤버 → 묶음. 좁은 정수는 정규형(부호 확장)으로 들어가고 실수 강등은 포화한다.
        values.count = -7;
        CHECK(Copies(scene, values, "count", bag, "Count", Kind::Plain));
        CHECK(bag.GetInt64("Count").Value() == -7);
        values.precise = 1e12;
        CHECK(Copies(scene, values, "precise", bag, "Count", Kind::Promote));
        CHECK(bag.GetInt64("Count").Value() == NumericLimits<int32>::Max());
        values.ready = 0;
        CHECK(Copies(scene, values, "ready", bag, "Flag", Kind::Bit));
        CHECK(!bag.GetBool("Flag").Value());
        values.mode = TestContextEnum::First;
        CHECK(Copies(scene, values, "mode", bag, "Mode", Kind::Plain));
        CHECK(bag.GetEnum("Mode", mode).Value() == 0);
        values.inner.value = 5;
        CHECK(Copies(scene, values, "inner", bag, "Inner", Kind::Complex));
        CHECK(static_cast<const TestContextValue*>(bag.GetStruct("Inner", inner).Value())->value ==
              5);

        // 참조: 파생 → 기반만 받는다. Soft는 경로까지 옮긴다.
        ObjectHandle handle;
        handle.registry = 3;
        handle.slot = 9;
        handle.generation = 2;
        values.derivedOwner = WeakObjectRef<TestDerivedContextObject>(handle);
        CHECK(Copies(scene, values, "derivedOwner", bag, "Owner", Kind::Complex));
        CHECK(Copies(scene, bag, "Owner", values, "owner", Kind::Complex));
        CHECK(values.owner.Handle() == handle);
        CHECK(Incompatible(scene, values, "owner", bag, "Derived"));
        REQUIRE(values.softOwner.TryAssign(AssetId{Guid{BagIdHigh, 77}}, "Main.Rock"));
        CHECK(Copies(scene, values, "softOwner", bag, "Soft", Kind::Complex));
        BindingValues back(allocator);
        CHECK(Copies(scene, bag, "Soft", back, "softOwner", Kind::Complex));
        CHECK(back.softOwner.asset == values.softOwner.asset);
        CHECK(back.softOwner.objectPath.View() == StringView("Main.Rock"));

        // 묶음 → 묶음, 객체 handle → 묶음 weak 칸.
        PropertyBag other;
        REQUIRE(MakeBag(types, allocator, members, other));
        REQUIRE(bag.SetInt64("Count", 44));
        CHECK(Copies(scene, bag, "Count", other, "Count", Kind::Plain));
        CHECK(Copies(scene, bag, "Count", other, "Precise", Kind::Promote));
        CHECK(Copies(scene, bag, "Soft", other, "Soft", Kind::Complex));
        CHECK(other.GetInt64("Count").Value() == 44 && other.GetFloat64("Precise").Value() == 44.0);

        // Class는 대상 형식까지 같아야 한다(7.7절 — 파생 대상은 Weak·Soft만 받는다).
        FieldValue kind(allocator);
        kind.kind = ValueKind::ClassReference;
        kind.guid = GeneratedType<TestDerivedContextObject>::Id();
        REQUIRE(bag.SetValue("Kind", kind));
        CHECK(Copies(scene, bag, "Kind", other, "Kind", Kind::Plain));
        FieldValue kindRead(allocator);
        REQUIRE(other.GetValue("Kind", kindRead));
        CHECK(kindRead.guid == kind.guid);
        CHECK(Incompatible(scene, bag, "DerivedKind", other, "Kind"));

        Side owner;
        REQUIRE(Member(scene, other, "Owner", owner));
        StateTreeCopyValues::WriteWeakHandle(owner.End(), owner.Value(), handle);
        FieldValue read(allocator);
        REQUIRE(other.GetValue("Owner", read));
        CHECK(read.reference == handle);
    }

    CHECK(types.PropertyBags().Collect());
}

// Array·Map: 생성 상자는 C++ Array와 같은 형식이고, 형식 지움 Array는 원소마다 옮긴다. Map·Set은
// 묶음끼리만 된다.
TEST(StateTreeCopyValues_BagContainers) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.env.allocator;
    TypeRegistry& types = scene.registry.Types();
    const TypeId mode = GeneratedType<TestContextEnum>::Id();
    const TypeId inner = GeneratedType<TestContextValue>::Id();
    constexpr PropertyBagContainerType List = PropertyBagContainerType::Array;
    const BagMember members[] = {
        {"Counts", PropertyBagPropertyType::Int32, TypeId{}, List},
        {"Modes", PropertyBagPropertyType::Enum, mode, List},
        {"Labels", PropertyBagPropertyType::Struct, inner, List},
        {"Costs", PropertyBagPropertyType::Struct, inner, PropertyBagContainerType::Map,
         PropertyBagPropertyType::Int32},
        {"Marks", PropertyBagPropertyType::Int32, TypeId{}, PropertyBagContainerType::Set},
        {"Owners", PropertyBagPropertyType::Object, GeneratedType<TestContextObject>::Id(), List},
        {"DerivedOwners", PropertyBagPropertyType::Object,
         GeneratedType<TestDerivedContextObject>::Id(), List}};
    {
        PropertyBag bag;
        REQUIRE(MakeBag(types, allocator, members, bag));
        BindingValues values(allocator);

        // C++ → 묶음 → C++.
        REQUIRE(values.counts.TryPushBack(4));
        REQUIRE(values.counts.TryPushBack(-9));
        CHECK(Copies(scene, values, "counts", bag, "Counts", Kind::Complex));
        CHECK(Copies(scene, bag, "Counts", values, "ratios", Kind::PromoteArray));
        REQUIRE(values.ratios.Size() == 2);
        CHECK(values.ratios[0] == 4.0 && values.ratios[1] == -9.0);

        // enum 원소는 int64 칸이다. 셋을 옮겨 이웃 원소를 덮어쓰지 않는지 본다.
        const TestContextEnum wanted[] = {TestContextEnum::Second, TestContextEnum::First,
                                          TestContextEnum::Second};
        for (TestContextEnum value : wanted) {
            REQUIRE(values.modes.TryPushBack(value));
        }

        CHECK(Copies(scene, values, "modes", bag, "Modes", Kind::PromoteArray));
        const PropertyBagArrayView modes = bag.GetArray("Modes").Value();
        REQUIRE(modes.Num() == 3);
        FieldValue read(allocator);
        for (usize index = 0; index < 3; ++index) {
            REQUIRE(modes.GetValue(index, read));
            CHECK(read.signedInteger == static_cast<int64>(wanted[index]));
        }

        BindingValues back(allocator);
        REQUIRE(back.modes.TryResize(5));
        CHECK(Copies(scene, bag, "Modes", back, "modes", Kind::PromoteArray));
        REQUIRE(back.modes.Size() == 3);
        CHECK(back.modes[0] == wanted[0] && back.modes[1] == wanted[1] &&
              back.modes[2] == wanted[2]);
        // enum 원소 → 수 원소 승격(underlying uint8 → int32).
        CHECK(Copies(scene, bag, "Modes", back, "counts", Kind::PromoteArray));
        REQUIRE(back.counts.Size() == 3);
        CHECK(back.counts[0] == 1 && back.counts[1] == 0 && back.counts[2] == 1);

        // struct 원소.
        REQUIRE(values.labels.TryResize(2));
        values.labels[1].value = 8;
        CHECK(Copies(scene, values, "labels", bag, "Labels", Kind::PromoteArray));
        CHECK(Copies(scene, bag, "Labels", back, "labels", Kind::PromoteArray));
        REQUIRE(back.labels.Size() == 2);
        CHECK(back.labels[0].value == 0 && back.labels[1].value == 8);

        // 묶음 → 묶음은 상자째 옮긴다.
        FieldValue key(allocator);
        key.kind = ValueKind::Int32;
        key.signedInteger = 6;
        PropertyBagMapRef costsRef = bag.GetMutableMap("Costs").Value();
        REQUIRE(costsRef.SetStruct(key, inner, &values.labels[1]));
        PropertyBagSetRef marksRef = bag.GetMutableSet("Marks").Value();
        REQUIRE(marksRef.Add(key));
        PropertyBag other;
        REQUIRE(MakeBag(types, allocator, members, other));
        CHECK(Copies(scene, bag, "Counts", other, "Counts", Kind::Complex));
        CHECK(Copies(scene, bag, "Modes", other, "Modes", Kind::BagContainer));
        CHECK(Copies(scene, bag, "Labels", other, "Labels", Kind::BagContainer));
        CHECK(Copies(scene, bag, "Costs", other, "Costs", Kind::BagContainer));
        CHECK(Copies(scene, bag, "Marks", other, "Marks", Kind::BagContainer));
        CHECK(other.GetArray("Modes").Value().Num() == 3);
        CHECK(other.GetSet("Marks").Value().Num() == 1);
        auto cost = other.GetMap("Costs").Value().FindStruct(key, inner);
        REQUIRE(cost);
        CHECK(static_cast<const TestContextValue*>(cost.Value())->value == 8);

        // 파생 대상 Weak 배열 → 기반 대상 Weak 배열은 원소마다 옮긴다. 거꾸로는 받지 않는다.
        FieldValue reference(allocator);
        reference.kind = ValueKind::WeakObjectReference;
        reference.reference.registry = 3;
        reference.reference.slot = 9;
        reference.reference.generation = 2;
        PropertyBagArrayRef derivedOwners = bag.GetMutableArray("DerivedOwners").Value();
        REQUIRE(derivedOwners.AddDefault());
        REQUIRE(derivedOwners.AddValue(reference));
        CHECK(Copies(scene, bag, "DerivedOwners", other, "Owners", Kind::PromoteArray));
        const PropertyBagArrayView owners = other.GetArray("Owners").Value();
        REQUIRE(owners.Num() == 2);
        REQUIRE(owners.GetValue(0, read));
        CHECK(read.reference == ObjectHandle{});
        REQUIRE(owners.GetValue(1, read));
        CHECK(read.reference == reference.reference);
        CHECK(Incompatible(scene, bag, "Owners", other, "DerivedOwners"));
        CHECK(Incompatible(scene, bag, "Costs", other, "Marks"));
        CHECK(Incompatible(scene, bag, "Marks", values, "counts"));

        // 형식 지움 Map과 같은 형식의 C++ Map은 호환되지 않는다(SRD57).
        Side costs;
        REQUIRE(Member(scene, bag, "Costs", costs));
        const StateTreeCopyRules::EndType erased =
            StateTreeCopyRules::EndTypeOf(types, costs.location);
        StateTreeCopyRules::EndType native = erased;
        CHECK(erased.erased);
        native.erased = false;
        CHECK(!StateTreeCopyRules::Decide(types, erased, native).compatible);
        CHECK(!StateTreeCopyRules::Decide(types, native, erased).compatible);
    }

    CHECK(types.PropertyBags().Collect());
}

// 다른 struct 안의 묶음은 통째 값이다. 그 멤버로 내려가는 경로는 NotStruct로 거부한다(묶음이 root일
// 때만 멤버를 푼다 — 7.2·8.2절).
TEST(StateTreeCopyValues_NestedBagPathRejected) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeScene scene;
    REQUIRE(scene.registered);
    TypeRegistry& types = scene.registry.Types();
    auto root =
        types.AcquireValueType(GeneratedType<StateTreeCompactParameters>::Id(), TypeKind::Struct);
    REQUIRE(root);
    const PathStep steps[] = {
        PathStep{state_tree_binding_test::FieldOf(
            scene, GeneratedType<StateTreeCompactParameters>::Id(), "parameters")},
        PathStep{Guid{BagIdHigh, 1}}};
    ValueLocation location;
    PropertyPathFailure failure;
    auto resolved =
        ResolveValueLocation(types, root.Value(), PropertyPath{Span<const PathStep>(steps)},
                             Span<const TypeId>(), location, &failure);
    CHECK(!resolved && resolved.Error() == ErrorCode::TypeMismatch);
    CHECK(failure.reason == PropertyPathError::NotStruct && failure.step == 1);
}

// 할당이 실패한 복사는 OutOfMemory이고 대상 칸·상자는 그대로다. 실패 자리를 처음부터 하나씩 옮겨
// 지역 값의 할당과 대상의 할당을 모두 지난다.
TEST(StateTreeCopyValues_BagAllocationFailure) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    TreeScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.env.allocator;
    TypeRegistry& types = scene.registry.Types();
    NFailAllocator failing(allocator);
    const TypeId object = GeneratedType<TestContextObject>::Id();
    const BagMember members[] = {{"Soft", PropertyBagPropertyType::SoftObject, object},
                                 {"Modes", PropertyBagPropertyType::Enum,
                                  GeneratedType<TestContextEnum>::Id(),
                                  PropertyBagContainerType::Array}};
    {
        PropertyBag source;
        PropertyBag target;
        REQUIRE(MakeBag(types, allocator, members, source));
        REQUIRE(MakeBag(types, failing, members, target));
        FieldValue soft(allocator);
        soft.kind = ValueKind::SoftObjectReference;
        soft.guid = Guid{BagIdHigh, 80};
        REQUIRE(soft.string.TryAssign("A.Long.Object.Path.That.Does.Not.Fit.In.Place"));
        REQUIRE(source.SetValue("Soft", soft));
        PropertyBagArrayRef sourceModes = source.GetMutableArray("Modes").Value();
        REQUIRE(sourceModes.AddDefault());
        FieldValue kept(allocator);
        kept.kind = ValueKind::SoftObjectReference;
        kept.guid = Guid{BagIdHigh, 81};
        REQUIRE(kept.string.TryAssign("Kept"));
        REQUIRE(target.SetValue("Soft", kept));

        // 소스의 원소는 하나, 대상은 빈 배열이라 성공해야만 길이가 1이다.
        const auto untouched = [&](StringView name) noexcept {
            if (name == StringView("Modes")) {
                return target.GetArray("Modes").Value().Num() == 0;
            }

            FieldValue read(allocator);
            return target.GetValue("Soft", read) && read.guid == kept.guid &&
                   read.string.View() == kept.string.View();
        };
        const StringView names[] = {"Soft", "Modes"};
        for (StringView name : names) {
            Side from;
            Side to;
            REQUIRE(Member(scene, source, name, from));
            REQUIRE(Member(scene, target, name, to));
            const StateTreeCopyRules::Decision decision = Decide(from, to);
            REQUIRE(decision.compatible);
            constexpr usize MaxAttempts = 16;
            usize failures = 0;
            bool succeeded = false;
            while (!succeeded && failures < MaxAttempts) {
                failing.FailOnAttempt(failures + 1);
                auto copied = CopyWith(decision, from, to, failing);
                failing.DisableFailure();
                succeeded = copied.IsOk();
                if (!succeeded) {
                    ++failures;
                    CHECK(copied.Error() == ErrorCode::OutOfMemory);
                    CHECK(untouched(name));
                }
            }

            CHECK(succeeded && !untouched(name));
            // Soft는 지역 값과 대상 칸이 따로 할당한다.
            CHECK(failures >= (name == StringView("Soft") ? usize{2} : usize{1}));
        }
    }

    CHECK(types.PropertyBags().Collect());
}

} // namespace state_tree_copy_values_tests_file

} // namespace rocks::test
