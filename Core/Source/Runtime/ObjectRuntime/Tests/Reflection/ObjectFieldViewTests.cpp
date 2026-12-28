#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/BitfieldFixture.generated.h>
#include <ReflectionTestFixtures/GetterFixture.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectFieldView.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <Object/ValueLocation.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// 객체 필드의 값 자리 시험이다(Object/ObjectFieldView.h·ResolveObjectValueLocation —
// Docs/Design/StateTree 12.10절): 수·String·struct 멤버·배열 원소·정적 배열 원소·Optional 통째·약한
// 참조·강한 참조, bit 필드와 struct 안 bit 멤버, 상속 필드, getter 필드(값은 getter 사본 — 열 때
// 한 번), 열려 있는 동안 쓰기 거부, 실패 사유(없는 필드·클래스 아님·빈 경로·값 자리 없는 필드·다른
// 클래스·죽은 객체·getter 실패)와 실패 뒤 닫힘.
using namespace rocks;
namespace object_field_view_tests_file {

using reflection_fixture::AssignHolder;
using reflection_fixture::AssignPoint;
using reflection_fixture::AssignTarget;
using reflection_fixture::BitfieldChild;
using reflection_fixture::BitfieldFlags;
using reflection_fixture::BitfieldHolder;
using reflection_fixture::GetterWidget;
using reflection_fixture::GetterWidgetChild;

namespace {

template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("fixture field missing");
}

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

struct Fixture {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration registration{types, allocator};
    ObjectRegistry registry{allocator, types, {0x4f464c44, 1}};
    ObjectAccessContext access = registry.OwnerAccess();

    bool Start() noexcept {
        return static_cast<bool>(
            generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        return created ? Move(created.Value()) : RootRef<T>();
    }

    template <class T>
    T* Get(const RootRef<T>& root) noexcept {
        auto borrowed = registry.Resolve<T>(access, root.Handle());
        if (!borrowed) {
            return nullptr;
        }

        auto target = borrowed.Value().Get();
        return target ? target.Value() : nullptr;
    }

    // 클래스 T의 text 경로를 푼다.
    template <class T>
    Result<void> Resolve(StringView text, ValueLocation& out,
                         PropertyPathFailure* failure = nullptr) noexcept {
        auto lease = types.Acquire(TypeIdOf<T>());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
            return parsed;
        }

        return ResolveObjectValueLocation(registry, access, lease.Value(), path.View(), {}, out,
                                          failure);
    }
};

// view가 연 값에서 location의 단계를 따라간 주소다.
template <class V>
const V* At(const ObjectFieldView& view, const ValueLocation& location) noexcept {
    return static_cast<const V*>(
        ResolveValueSteps(location.Steps(), const_cast<void*>(view.Value())));
}

} // namespace

TEST(ObjectFieldView_ReadsValuesInPlace) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto root = fixture.Make<AssignHolder>();
    AssignHolder* holder = fixture.Get(root);
    REQUIRE(holder);
    holder->count = 5;
    REQUIRE(holder->label.TryAssign("name"));
    REQUIRE(holder->points.TryPushBack(AssignPoint{}));
    REQUIRE(holder->points.TryPushBack(AssignPoint{}));
    holder->points[1].y = 9;
    holder->pair[1].x = 7;
    holder->inner.point.y = 3;
    holder->limit.Emplace(11);

    ObjectFieldView view(fixture.allocator);
    CHECK(view.Value() == nullptr);

    ValueLocation location;
    REQUIRE(fixture.Resolve<AssignHolder>("count", location));
    CHECK(location.Kind() == ValueKind::Int32);
    CHECK(location.Steps().IsEmpty());
    CHECK(location.CanCopy());
    CHECK(!location.IsWholeValue());
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      FieldOf<AssignHolder>("count")));
    CHECK(view.Value() == &holder->count);

    REQUIRE(fixture.Resolve<AssignHolder>("label", location));
    CHECK(location.Kind() == ValueKind::Utf8String);
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      FieldOf<AssignHolder>("label")));
    CHECK(At<String>(view, location) == &holder->label);

    REQUIRE(fixture.Resolve<AssignHolder>("inner.point.y", location));
    CHECK(location.Steps().Size() == 2);
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      FieldOf<AssignHolder>("inner")));
    CHECK(At<int32>(view, location) == &holder->inner.point.y);

    REQUIRE(fixture.Resolve<AssignHolder>("points[1].y", location));
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      FieldOf<AssignHolder>("points")));
    CHECK(At<int32>(view, location) == &holder->points[1].y);
    REQUIRE(fixture.Resolve<AssignHolder>("points[2].y", location));
    CHECK(At<int32>(view, location) == nullptr);
    REQUIRE(fixture.Resolve<AssignHolder>("points", location));
    CHECK(location.ElementKind() == ValueKind::Struct);
    CHECK(location.ElementAddress() != nullptr);

    REQUIRE(fixture.Resolve<AssignHolder>("pair[1].x", location));
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      FieldOf<AssignHolder>("pair")));
    CHECK(At<int32>(view, location) == &holder->pair[1].x);

    REQUIRE(fixture.Resolve<AssignHolder>("limit", location));
    CHECK(location.Kind() == ValueKind::Optional);
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      FieldOf<AssignHolder>("limit")));
    CHECK(At<Optional<int32>>(view, location) == &holder->limit);

    view.Close();
    CHECK(view.Value() == nullptr);
}

TEST(ObjectFieldView_ReadsReferences) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto root = fixture.Make<AssignHolder>();
    AssignHolder* holder = fixture.Get(root);
    REQUIRE(holder);

    ValueLocation location;
    REQUIRE(fixture.Resolve<AssignHolder>("peer", location));
    CHECK(location.Kind() == ValueKind::WeakObjectReference);
    CHECK(location.TargetType() == TypeIdOf<AssignTarget>());

    ObjectFieldView view(fixture.allocator);
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      FieldOf<AssignHolder>("peer")));
    CHECK(view.Value() == &holder->peer);

    REQUIRE(fixture.Resolve<AssignHolder>("next", location));
    CHECK(location.Kind() == ValueKind::ObjectReference);
    CHECK(location.TargetType() == TypeIdOf<AssignTarget>());
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      FieldOf<AssignHolder>("next")));
    CHECK(view.Value() == &holder->next);
}

// 참조 배열의 원소는 ObjectRef<T>와 배치가 같은 handle 칸이다. 값 연산이 없어 읽기만 한다.
TEST(ObjectFieldView_ReadsReferenceElements) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto root = fixture.Make<AssignHolder>();
    auto target = fixture.Make<AssignTarget>();
    AssignHolder* holder = fixture.Get(root);
    REQUIRE(holder && fixture.Get(target));
    {
        // 배열을 바꾸는 동안 owner를 빌려야 한다.
        auto borrowed = fixture.registry.Resolve<AssignHolder>(fixture.access, root.Handle());
        REQUIRE(borrowed);
        REQUIRE(fixture.registry.AddReference(fixture.access, root.Handle(), holder->group,
                                              ObjectHandle{}));
        REQUIRE(fixture.registry.AddReference(fixture.access, root.Handle(), holder->group,
                                              target.Handle()));
    }

    ValueLocation location;
    REQUIRE(fixture.Resolve<AssignHolder>("group[1]", location));
    CHECK(location.Kind() == ValueKind::ObjectReference);
    CHECK(location.TargetType() == TypeIdOf<AssignTarget>());
    CHECK(!location.CanCopy());
    ObjectFieldView view(fixture.allocator);
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      FieldOf<AssignHolder>("group")));
    const auto* element = At<ObjectRef<AssignTarget>>(view, location);
    REQUIRE(element);
    CHECK(element->Handle() == target.Handle());
    REQUIRE(fixture.Resolve<AssignHolder>("group[0]", location));
    element = At<ObjectRef<AssignTarget>>(view, location);
    CHECK(element != nullptr && element->Handle().IsNull());
    REQUIRE(fixture.Resolve<AssignHolder>("group[2]", location));
    CHECK(At<void>(view, location) == nullptr);
}

TEST(ObjectFieldView_ReadsBits) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto root = fixture.Make<BitfieldChild>();
    BitfieldChild* child = fixture.Get(root);
    REQUIRE(child);
    child->off = 1;
    child->flags.second = 1;

    ObjectFieldView view(fixture.allocator);
    ValueLocation location;
    // 기반 클래스로 푼 필드를 파생 객체에서 읽는다.
    REQUIRE(fixture.Resolve<BitfieldHolder>("off", location));
    REQUIRE(location.IsBit());
    CHECK(location.Kind() == ValueKind::Bool);
    CHECK(location.Steps().IsEmpty());
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<BitfieldHolder>(),
                      FieldOf<BitfieldHolder>("off")));
    CHECK(location.ReadBit()(view.Value()));
    REQUIRE(fixture.Resolve<BitfieldHolder>("on", location));
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<BitfieldHolder>(),
                      FieldOf<BitfieldHolder>("on")));
    CHECK(!location.ReadBit()(view.Value()));

    REQUIRE(fixture.Resolve<BitfieldHolder>("flags.second", location));
    REQUIRE(location.IsBit());
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<BitfieldHolder>(),
                      FieldOf<BitfieldHolder>("flags")));
    CHECK(location.ReadBit()(At<void>(view, location)));
}

// getter가 있는 필드는 getter 값의 사본이다. 사본은 열 때 한 번 만들고, 상속한 필드도 같다.
TEST(ObjectFieldView_ReadsThroughGetter) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto root = fixture.Make<GetterWidgetChild>();
    GetterWidgetChild* widget = fixture.Get(root);
    REQUIRE(widget);
    widget->level = 1;
    widget->shownLevel = 7;
    REQUIRE(widget->shownItems.TryPushBack(10));
    REQUIRE(widget->shownItems.TryPushBack(20));
    uint32 calls = 0;
    widget->counter = &calls;

    ObjectFieldView view(fixture.allocator);
    ValueLocation location;
    REQUIRE(fixture.Resolve<GetterWidgetChild>("level", location));
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<GetterWidget>(),
                      FieldOf<GetterWidget>("level")));
    const int32* const level = At<int32>(view, location);
    REQUIRE(level);
    CHECK(*level == 7);
    CHECK(calls == 1);

    REQUIRE(fixture.Resolve<GetterWidgetChild>("items[1]", location));
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<GetterWidget>(),
                      FieldOf<GetterWidget>("items")));
    const int32* const item = At<int32>(view, location);
    REQUIRE(item);
    CHECK(*item == 20);
    CHECK(calls == 2);

    widget->failFill = true;
    CHECK(ErrorOf(view.Open(fixture.registry, fixture.access, root.Handle(),
                            TypeIdOf<GetterWidget>(), FieldOf<GetterWidget>("doubled"))) ==
          ErrorCode::OutOfMemory);
    CHECK(view.Value() == nullptr);
}

TEST(ObjectFieldView_BlocksWritesWhileOpen) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto root = fixture.Make<AssignHolder>();
    const Guid count = FieldOf<AssignHolder>("count");
    const PathStep step{count};
    const PropertyPath path{Span<const PathStep>(&step, 1)};
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = 4;

    ObjectFieldView view(fixture.allocator);
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      count));
    CHECK(ErrorOf(PathWrite(fixture.registry, fixture.access, root.Handle(), path, value)) ==
          ErrorCode::Busy);
    view.Close();
    CHECK(PathWrite(fixture.registry, fixture.access, root.Handle(), path, value));
}

TEST(ObjectFieldView_ReportsFailures) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto root = fixture.Make<AssignHolder>();
    const Guid count = FieldOf<AssignHolder>("count");
    ObjectFieldView view(fixture.allocator);
    REQUIRE(view.Open(fixture.registry, fixture.access, root.Handle(), TypeIdOf<AssignHolder>(),
                      count));

    // 실패하면 앞에 연 것도 닫힌다.
    CHECK(ErrorOf(view.Open(fixture.registry, fixture.access, root.Handle(),
                            TypeIdOf<BitfieldHolder>(), count)) == ErrorCode::TypeMismatch);
    CHECK(view.Value() == nullptr);
    CHECK(ErrorOf(view.Open(fixture.registry, fixture.access, root.Handle(),
                            TypeIdOf<AssignHolder>(), FieldOf<BitfieldHolder>("on"))) ==
          ErrorCode::NotFound);
    CHECK(!view.Open(fixture.registry, fixture.access, {}, TypeIdOf<AssignHolder>(), count));

    auto holderType = fixture.types.Acquire(TypeIdOf<AssignHolder>());
    auto pointType = fixture.types.AcquireValueType(TypeIdOf<AssignPoint>(), TypeKind::Struct);
    REQUIRE(holderType && pointType);
    ValueLocation location;
    PropertyPathFailure failure;
    CHECK(ErrorOf(ResolveObjectValueLocation(fixture.registry, fixture.access, holderType.Value(),
                                             PropertyPath{}, {}, location, &failure)) ==
          ErrorCode::TypeMismatch);
    CHECK(failure.reason == PropertyPathError::NotStruct);

    const PathStep pointStep{FieldOf<AssignPoint>("x")};
    const PropertyPath pointPath{Span<const PathStep>(&pointStep, 1)};
    CHECK(ErrorOf(ResolveObjectValueLocation(fixture.registry, fixture.access, pointType.Value(),
                                             pointPath, {}, location, &failure)) ==
          ErrorCode::TypeMismatch);
    CHECK(ErrorOf(ResolveObjectValueLocation(fixture.registry, fixture.access, holderType.Value(),
                                             pointPath, {}, location, &failure)) ==
          ErrorCode::NotFound);
    CHECK(failure.reason == PropertyPathError::UnknownField);

    const ObjectHandle dead = root.Handle();
    root.Reset();
    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(!view.Open(fixture.registry, fixture.access, dead, TypeIdOf<AssignHolder>(), count));
}

// 다른 registry의 실행 문맥 안에서도 연다(World Tick 안에서 에셋 읽기). getter도 그 객체의
// 문맥에서 돈다. 같은 view로 다른 registry의 객체를 이어서 연다.
TEST(ObjectFieldView_OpensInsideAnotherContext) {
    Fixture assets;
    REQUIRE(assets.Start());
    ObjectRegistry world(assets.allocator, assets.types, {0x4f464c46, 1});
    const ObjectAccessContext worldAccess = world.OwnerAccess();
    auto near = world.NewObject<AssignHolder>(worldAccess, TypeIdOf<AssignHolder>(), {}, {});
    REQUIRE(near);
    auto plain = assets.Make<AssignHolder>();
    AssignHolder* const holder = assets.Get(plain);
    REQUIRE(holder != nullptr);
    auto widget = assets.Make<GetterWidget>();
    const Guid count = FieldOf<AssignHolder>("count");

    ObjectAccessScope scope(worldAccess);
    ObjectFieldView view(assets.allocator);
    REQUIRE(view.Open(world, worldAccess, near.Value().Handle(), TypeIdOf<AssignHolder>(), count));
    const void* const first = view.Value();
    REQUIRE(
        view.Open(assets.registry, assets.access, plain.Handle(), TypeIdOf<AssignHolder>(), count));
    CHECK(view.Value() == &holder->count && view.Value() != first);
    CHECK(view.Open(assets.registry, assets.access, widget.Handle(), TypeIdOf<GetterWidget>(),
                    FieldOf<GetterWidget>("level")));
    // 다른 registry의 객체는 없는 객체다.
    CHECK(ErrorOf(view.Open(world, worldAccess, plain.Handle(), TypeIdOf<AssignHolder>(), count)) ==
          ErrorCode::StaleHandle);
    CHECK(view.Value() == nullptr);

    auto current = ObjectAccessScope::Current();
    REQUIRE(current);
    CHECK(current.Value().context == worldAccess.context);
}

// 경로 thunk가 없는 필드는 값 자리를 주지 못한다.
TEST(ObjectFieldView_NeedsPathAccess) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(GeneratedType<BitfieldFlags>::Register(types));
    const Guid on = FieldOf<BitfieldHolder>("on");
    RuntimeTypeOps ops = GeneratedType<BitfieldHolder>::Ops();
    Array<RuntimeFieldOps> fields(allocator);
    for (const RuntimeFieldOps& field : ops.fields) {
        REQUIRE(fields.TryPushBack(field));
        if (field.fieldId == on) {
            fields[fields.Size() - 1].path = nullptr;
        }
    }

    ops.fields = fields.View();
    auto token = types.Register(GeneratedType<BitfieldHolder>::Schema(), Move(ops));
    REQUIRE(token);
    ObjectRegistry registry(allocator, types, {0x4f464c45, 1});
    const ObjectAccessContext access = registry.OwnerAccess();
    auto root = registry.NewObject<BitfieldHolder>(access, TypeIdOf<BitfieldHolder>(), {}, {});
    REQUIRE(root);
    ObjectFieldView view(allocator);
    CHECK(ErrorOf(view.Open(registry, access, root.Value().Handle(), TypeIdOf<BitfieldHolder>(),
                            on)) == ErrorCode::Unsupported);
    CHECK(view.Value() == nullptr);
    CHECK(view.Open(registry, access, root.Value().Handle(), TypeIdOf<BitfieldHolder>(),
                    FieldOf<BitfieldHolder>("off")));

    auto lease = types.Acquire(TypeIdOf<BitfieldHolder>());
    REQUIRE(lease);
    const PathStep step{on};
    ValueLocation location;
    PropertyPathFailure failure;
    CHECK(ErrorOf(ResolveObjectValueLocation(registry, access, lease.Value(),
                                             PropertyPath{Span<const PathStep>(&step, 1)}, {},
                                             location, &failure)) == ErrorCode::Unsupported);
    CHECK(failure.reason == PropertyPathError::NoPathAccess);
}

} // namespace object_field_view_tests_file
