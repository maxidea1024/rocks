#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/GetterFixture.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectFieldEdit.h>
#include <Object/ObjectFieldShape.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// 객체 필드 통째 쓰기 시험이다(Object/ObjectFieldEdit.h — Docs/Design/StateTree 13.4절): 수·String·
// struct·배열, setter를 거치는 필드, 연 뒤 바뀐 객체, 형식이 다른 필드, 쓸 수 없는 필드, 닫힘.
using namespace rocks;
namespace object_field_edit_tests_file {

using reflection_fixture::AssignHolder;
using reflection_fixture::AssignPoint;
using reflection_fixture::GetterWidget;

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

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

struct Fixture {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration registration{types, allocator};
    ObjectRegistry registry{allocator, types, {0x4f464544, 1}};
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

    template <class T>
    Result<void> Open(ObjectFieldEdit& edit, const RootRef<T>& root, StringView field,
                      const ObjectFieldShape* expected = nullptr) noexcept {
        return edit.Open(registry, access, root.Handle(), TypeIdOf<T>(), FieldOf<T>(field),
                         expected);
    }
};

} // namespace

TEST(ObjectFieldEdit_WritesWholeValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto root = fixture.Make<AssignHolder>();
    AssignHolder* const holder = fixture.Get(root);
    REQUIRE(holder);
    holder->count = 5;
    REQUIRE(holder->points.TryPushBack(AssignPoint{}));

    ObjectFieldEdit edit(fixture.registry.ObjectAllocator());
    CHECK(edit.Value() == nullptr);
    CHECK(ErrorOf(edit.Commit()) == ErrorCode::NotReady);

    REQUIRE(fixture.Open(edit, root, "count"));
    CHECK(*static_cast<int32*>(edit.Value()) == 5);
    *static_cast<int32*>(edit.Value()) = 8;
    CHECK(holder->count == 5);
    CHECK(edit.Commit());
    CHECK(holder->count == 8 && edit.Value() == nullptr);

    REQUIRE(fixture.Open(edit, root, "label"));
    REQUIRE(static_cast<String*>(edit.Value())->TryAssign("a label that does not fit inline"));
    CHECK(edit.Commit());
    CHECK(holder->label.View() == "a label that does not fit inline");

    REQUIRE(fixture.Open(edit, root, "points"));
    auto& points = *static_cast<Array<AssignPoint>*>(edit.Value());
    REQUIRE(points.Size() == 1 && points.TryPushBack(AssignPoint{}));
    points[1].y = 9;
    CHECK(edit.Commit());
    CHECK(holder->points.Size() == 2 && holder->points[1].y == 9);

    // 넣지 않은 사본은 버린다.
    REQUIRE(fixture.Open(edit, root, "points"));
    static_cast<Array<AssignPoint>*>(edit.Value())->Clear();
    REQUIRE(fixture.Open(edit, root, "count"));
    CHECK(edit.Commit());
    CHECK(holder->points.Size() == 2 && holder->count == 8);
}

// setter가 있는 필드는 setter를 거친다.
TEST(ObjectFieldEdit_GoesThroughSetter) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto root = fixture.Make<GetterWidget>();
    GetterWidget* const widget = fixture.Get(root);
    REQUIRE(widget);
    ObjectFieldEdit edit(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Open(edit, root, "level"));
    *static_cast<int32*>(edit.Value()) = 3;
    CHECK(widget->syncs == 0);
    CHECK(edit.Commit());
    CHECK(widget->level == 3 && widget->shownLevel == 3 && widget->syncs == 1);
}

// 연 뒤 바뀐 객체, 형식이 달라진 필드, 읽기 전용과 강한 참조, 없는 필드와 객체를 거부한다.
TEST(ObjectFieldEdit_Rejects) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto root = fixture.Make<AssignHolder>();
    AssignHolder* const holder = fixture.Get(root);
    REQUIRE(holder);
    ObjectFieldEdit edit(fixture.registry.ObjectAllocator());
    ObjectFieldEdit other(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Open(edit, root, "count"));
    REQUIRE(fixture.Open(other, root, "count"));
    *static_cast<int32*>(edit.Value()) = 1;
    *static_cast<int32*>(other.Value()) = 2;
    CHECK(other.Commit());
    CHECK(ErrorOf(edit.Commit()) == ErrorCode::Busy);
    CHECK(holder->count == 2);

    {
        auto type = fixture.types.Acquire(TypeIdOf<AssignHolder>());
        REQUIRE(type);
        const auto shapeOf = [&](StringView name) noexcept {
            return ObjectFieldShape::Of(type.Value(),
                                        type.Value().FieldIndex(FieldOf<AssignHolder>(name)));
        };
        const ObjectFieldShape count = shapeOf("count");
        const ObjectFieldShape label = shapeOf("label");
        CHECK(fixture.Open(edit, root, "count", &count));
        CHECK(ErrorOf(fixture.Open(edit, root, "count", &label)) == ErrorCode::Unsupported);
        CHECK(edit.Value() == nullptr);
    }

    CHECK(ErrorOf(fixture.Open(edit, root, "next")) == ErrorCode::Unsupported);
    const Result<void> locked = fixture.Open(edit, root, "locked");
    CHECK(ErrorOf(locked ? edit.Commit() : Result<void>::Failure(locked.Error())) ==
          ErrorCode::Unsupported);
    CHECK(ErrorOf(edit.Open(fixture.registry, fixture.access, root.Handle(),
                            TypeIdOf<AssignHolder>(), FieldOf<GetterWidget>("level"))) ==
          ErrorCode::NotFound);
    CHECK(ErrorOf(edit.Open(fixture.registry, fixture.access, root.Handle(),
                            TypeIdOf<GetterWidget>(), FieldOf<GetterWidget>("level"))) ==
          ErrorCode::TypeMismatch);

    const ObjectHandle gone = root.Handle();
    root.Reset();
    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(!edit.Open(fixture.registry, fixture.access, gone, TypeIdOf<AssignHolder>(),
                     FieldOf<AssignHolder>("count")));
}

} // namespace object_field_edit_tests_file
