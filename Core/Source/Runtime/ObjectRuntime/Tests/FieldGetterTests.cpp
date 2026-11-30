#include <ReflectionTestFixtures/GetterFixture.generated.h>
#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/DetachedPath.h>
#include <Object/FieldNotifications.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// Getter 지정자 시험이다(Docs/Design/ChangeNotification.ko.md CN2c — CN-D25). fixture의 getter는
// 필드 메모리와 다른 출처(shown*)를 돌려주므로 값으로 가린다: 게시된 객체의 경로 읽기(최상위 단일
// 값·하위 원소·길이·분리·상속 필드·Map 키 목록·Contains·Optional set 여부·InstancedStruct 담긴
// 타입과 멤버)는 getter 값이고 연산마다 getter를 한 번 부른다, 함수표 read는 메모리, setter 없는
// getter 필드의 원소 쓰기는 getter 값을 기준으로 메모리에 붙고(previous도 getter 값), 쓰기의
// previous는 getter 값, getter 필드 setter의 같은 값은 메모리·getter 둘 다 같을 때만
// 생략한다(최상위 값 전체 쓰기는 기준 값을 위해 getter를 부르지 않는다). 채우기 모양(ReadOnly 계산
// 값 — 실패 전파)· 정적 배열·오버로드 고르기, 상자 위 실패의 단계 번호, 등록 거부(참조 필드·path
// 없음)도 본다.
using namespace rocks;
using reflection_fixture::GetterWidget;
using reflection_fixture::GetterWidgetChild;
using reflection_fixture::NotifyHolder;
using reflection_fixture::NotifyKind;
using reflection_fixture::NotifyModel;
using reflection_fixture::NotifyPoint;
using reflection_fixture::NotifySlot;
using reflection_fixture::ValidRange;

namespace field_getter_tests_file {

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

struct Fixture {
    explicit Fixture(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registry(allocator_, types, {0x47455454, 1}) {
    }

    bool Start() noexcept {
        return GeneratedType<ValidRange>::Register(types) &&
               GeneratedType<GetterWidget>::Register(types) &&
               GeneratedType<GetterWidgetChild>::Register(types);
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        return created ? Move(created.Value()) : RootRef<T>();
    }

    GetterWidget* Get(ObjectHandle object) noexcept {
        auto borrowed = registry.Resolve<GetterWidget>(access, object);
        if (!borrowed) {
            return nullptr;
        }

        auto target = borrowed.Value().Get();
        return target ? target.Value() : nullptr;
    }

    // text 경로(GetterWidget 스키마 — 파생도 같은 필드 ID)를 만든다.
    PropertyPathBuffer Parse(const char* text) noexcept {
        PropertyPathBuffer path;
        auto lease = types.Acquire(TypeIdOf<GetterWidget>());
        CHECK(lease && ParsePropertyPath(lease.Value(), StringView(text), path));
        return path;
    }

    Result<int64> ReadInt(ObjectHandle object, const char* text) noexcept {
        FieldValue value(allocator);
        PropertyPathBuffer path = Parse(text);
        if (auto read = PathRead(registry, access, object, path.View(), value); !read) {
            return Result<int64>::Failure(read.Error());
        }

        return Result<int64>::Success(value.signedInteger);
    }

    Result<usize> Count(ObjectHandle object, const char* text) noexcept {
        PropertyPathBuffer path = Parse(text);
        return PathCount(registry, access, object, path.View());
    }

    // 함수표 read(늘 메모리 — codec과 같은 출처)로 최상위 필드를 읽는다.
    Result<void> ReadRegistered(ObjectHandle object, const char* name, FieldValue& out) noexcept {
        auto lease = types.Acquire(TypeIdOf<GetterWidget>());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const auto fields = lease.Value().Schema().fields;
        for (usize index = 0; index < fields.Size(); ++index) {
            if (StringView(fields[index].name.Data(), fields[index].name.Size()) ==
                StringView(name)) {
                const RuntimeFieldOps* ops = lease.Value().FieldOps(index);
                if (!ops || !ops->read || !ops->getter) {
                    return Result<void>::Failure(ErrorCode::Unsupported);
                }

                return ops->read(registry, access, object, out);
            }
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    FieldValue Int(int64 value) noexcept {
        FieldValue out(allocator);
        out.kind = ValueKind::Int32;
        out.signedInteger = value;
        return out;
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
};

// 메모리와 출처를 다르게 채운다: level 1 / 7, title "memory" / "shown", items {1,2} / {10,20,30},
// corners[2] 0 / 5.
void Diverge(GetterWidget& widget) noexcept {
    widget.level = 1;
    widget.shownLevel = 7;
    REQUIRE(widget.title.TryAssign("memory"));
    REQUIRE(widget.shownTitle.TryAssign("shown"));
    widget.items.Clear();
    REQUIRE(widget.items.TryPushBack(1));
    REQUIRE(widget.items.TryPushBack(2));
    widget.shownItems.Clear();
    REQUIRE(widget.shownItems.TryPushBack(10));
    REQUIRE(widget.shownItems.TryPushBack(20));
    REQUIRE(widget.shownItems.TryPushBack(30));
    widget.shownCorners[2] = 5;
}

} // namespace

// Map·Optional<struct>·InstancedStruct getter 필드의 경로 읽기(키 목록·Contains·set 여부·담긴 타입·
// 담긴 struct 멤버·멤버 분리)가 getter 값을 보고 연산마다 getter를 한 번 부른다(담긴 타입 해석도
// 상자 위 — 두 번 부르지 않는다). 메모리는 비어 있다.
TEST(FieldGetter_KeyedOptionalAndInstancedReads) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto root = fixture.Make<GetterWidget>();
        REQUIRE(!root.Handle().IsNull());
        const ObjectHandle object = root.Handle();
        GetterWidget* widget = fixture.Get(object);
        REQUIRE(widget);
        REQUIRE(widget->shownScores.Insert(3, 30));
        REQUIRE(widget->shownScores.Insert(4, 40));
        widget->shownRange.Emplace();
        widget->shownRange.Value().high = 6;
        REQUIRE(widget->shownPayload.Emplace<ValidRange>(fixture.types, allocator));
        widget->shownPayload.Get<ValidRange>()->high = 9;
        uint32 calls = 0;
        widget->counter = &calls;

        Array<FieldValue> keys(allocator);
        PropertyPathBuffer scores = fixture.Parse("scores");
        REQUIRE(PathReadKeys(fixture.registry, fixture.access, object, scores.View(), keys));
        CHECK(keys.Size() == 2 && keys[0].signedInteger == 3 && keys[1].signedInteger == 4);
        PropertyPathBuffer entry = fixture.Parse("scores[4]");
        CHECK(PathContains(fixture.registry, fixture.access, object, entry.View()).Value());
        CHECK(fixture.ReadInt(object, "scores[4]").Value() == 40);
        CHECK(calls == 3);

        PropertyPathBuffer range = fixture.Parse("range");
        CHECK(PathIsOptionalSet(fixture.registry, fixture.access, object, range.View()).Value());
        CHECK(fixture.ReadInt(object, "range.high").Value() == 6);
        DetachedValue boxed(allocator);
        PropertyPathBuffer high = fixture.Parse("range.high");
        REQUIRE(PathDetach(fixture.registry, fixture.access, object, high.View(), boxed));
        CHECK(calls == 6);

        PropertyPathBuffer payload = fixture.Parse("payload");
        auto contained =
            PathReadInstancedType(fixture.registry, fixture.access, object, payload.View());
        REQUIRE(contained);
        CHECK(contained.Value().IsValid() &&
              contained.Value().Schema().id == GeneratedType<ValidRange>::Schema().id);
        // 담긴 struct 멤버 경로는 객체 문맥으로 해석한다(해석이 담긴 타입을 getter 값에서 읽는다 —
        // 한 번). 멤버 읽기도 getter 한 번이다.
        PropertyPathBuffer member;
        REQUIRE(
            ParsePropertyPath(fixture.registry, fixture.access, object, "payload.high", member));
        CHECK(calls == 8);
        FieldValue value(allocator);
        REQUIRE(PathRead(fixture.registry, fixture.access, object, member.View(), value));
        CHECK(value.signedInteger == 9);
        CHECK(calls == 9);

        CHECK(!widget->range.HasValue() && widget->payload.IsEmpty() &&
              widget->scores.Count() == 0);
        widget->counter = nullptr;
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 상자 위 실패는 원래 경로의 단계로 알리고, 채우기 getter의 실패는 읽기의 실패다.
TEST(FieldGetter_FailuresPropagate) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto root = fixture.Make<GetterWidget>();
        REQUIRE(!root.Handle().IsNull());
        const ObjectHandle object = root.Handle();
        GetterWidget* widget = fixture.Get(object);
        REQUIRE(widget);
        Diverge(*widget);

        FieldValue value(allocator);
        PropertyPathFailure failure;
        PropertyPathBuffer outside = fixture.Parse("items[5]");
        CHECK(ErrorOf(PathRead(fixture.registry, fixture.access, object, outside.View(), value,
                               &failure)) == ErrorCode::InvalidArgument);
        CHECK(failure.step == 0 && failure.reason == PropertyPathError::IndexOutOfRange);

        widget->failFill = true;
        CHECK(ErrorOf(fixture.Count(object, "doubled")) == ErrorCode::OutOfMemory);
        CHECK(ErrorOf(fixture.ReadInt(object, "doubled[0]")) == ErrorCode::OutOfMemory);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 경로 읽기가 getter를 거친다: 최상위 단일 값(값 반환·const 참조 반환), 하위 원소·길이(배열·정적
// 배열), 채우기 모양(items 메모리의 두 배), 최상위 분리. 함수표 read는 메모리다. 상속 필드도
// getter를 거친다(등록이 기반에서 물려받는다).
TEST(FieldGetter_PathReadsGoThroughGetter) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto root = fixture.Make<GetterWidget>();
        auto child = fixture.Make<GetterWidgetChild>();
        REQUIRE(!root.Handle().IsNull() && !child.Handle().IsNull());
        const ObjectHandle objects[] = {root.Handle(), child.Handle()};
        for (const ObjectHandle object : objects) {
            GetterWidget* widget = fixture.Get(object);
            REQUIRE(widget);
            uint32 calls = 0;
            widget->counter = &calls;
            Diverge(*widget);

            CHECK(fixture.ReadInt(object, "level").Value() == 7);
            CHECK(fixture.Count(object, "items").Value() == 3);
            CHECK(fixture.ReadInt(object, "items[1]").Value() == 20);
            CHECK(fixture.ReadInt(object, "corners[2]").Value() == 5);
            CHECK(fixture.Count(object, "doubled").Value() == 2);
            CHECK(fixture.ReadInt(object, "doubled[1]").Value() == 4);
            CHECK(calls == 6);

            FieldValue title(allocator);
            PropertyPathBuffer titlePath = fixture.Parse("title");
            REQUIRE(PathRead(fixture.registry, fixture.access, object, titlePath.View(), title));
            CHECK(title.string.View() == "shown");

            DetachedValue box(allocator);
            PropertyPathBuffer itemsPath = fixture.Parse("items");
            REQUIRE(PathDetach(fixture.registry, fixture.access, object, itemsPath.View(), box));
            CHECK(fixture.Count(object, "items").Value() == 3);
            CHECK(PathCount(fixture.registry, fixture.access, PathTarget::Value(box),
                            itemsPath.View())
                      .Value() == 3);

            FieldValue memory(allocator);
            REQUIRE(fixture.ReadRegistered(object, "level", memory));
            CHECK(memory.signedInteger == 1);
            REQUIRE(fixture.ReadRegistered(object, "title", memory));
            CHECK(memory.string.View() == "memory");
            widget->counter = nullptr;
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// setter 없는 getter 필드의 원소 쓰기는 getter 값을 기준으로 상자에서 연산해 메모리에 붙인다(UE
// PerformOperationWithSetter의 setter 없는 갈래). ReadOnly 계산 값은 쓰이지 않는다.
TEST(FieldGetter_WritesWithoutSetterUseGetterBase) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto root = fixture.Make<GetterWidget>();
        REQUIRE(!root.Handle().IsNull());
        const ObjectHandle object = root.Handle();
        GetterWidget* widget = fixture.Get(object);
        REQUIRE(widget);
        Diverge(*widget);

        PropertyPathBuffer element = fixture.Parse("items[0]");
        FieldValue previous(allocator);
        REQUIRE(PathWrite(fixture.registry, fixture.access, object, element.View(), fixture.Int(99),
                          &previous));
        CHECK(previous.signedInteger == 10);
        widget = fixture.Get(object);
        REQUIRE(widget);
        CHECK(widget->items.Size() == 3);
        CHECK(widget->items[0] == 99 && widget->items[1] == 20 && widget->items[2] == 30);

        PropertyPathBuffer corner = fixture.Parse("corners[1]");
        REQUIRE(PathWrite(fixture.registry, fixture.access, object, corner.View(), fixture.Int(3)));
        CHECK(widget->corners[1] == 3 && widget->corners[2] == 5);

        PropertyPathBuffer doubled = fixture.Parse("doubled[0]");
        PropertyPathFailure failure;
        CHECK(ErrorOf(PathWrite(fixture.registry, fixture.access, object, doubled.View(),
                                fixture.Int(1), nullptr, &failure)) == ErrorCode::Unsupported);
        CHECK(failure.reason == PropertyPathError::ReadOnly);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 쓰기의 previous는 getter 값이다. getter 필드 setter(생성 setter·리플렉션 thunk)의 같은 값은
// 메모리와 getter 값이 둘 다 같을 때만 생략한다: 메모리만 같으면 Apply가 출처를 맞추고 통지한다.
TEST(FieldGetter_SetterSameValueChecksGetter) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto root = fixture.Make<GetterWidget>();
        REQUIRE(!root.Handle().IsNull());
        const ObjectHandle object = root.Handle();
        GetterWidget* widget = fixture.Get(object);
        REQUIRE(widget);
        Diverge(*widget);
        uint32 notified = 0;
        auto subscription = fixture.registry.TrySubscribeAll(
            fixture.access, object,
            FieldChangeDelegate::CreateLambda(
                [&notified](ObjectHandle, Guid) noexcept { ++notified; }));
        REQUIRE(subscription);

        // 리플렉션 쓰기: 메모리(1)와 같은 값이지만 getter(7)와 다르다 → Apply·통지.
        PropertyPathBuffer level = fixture.Parse("level");
        FieldValue previous(allocator);
        REQUIRE(PathWrite(fixture.registry, fixture.access, object, level.View(), fixture.Int(1),
                          &previous));
        CHECK(previous.signedInteger == 7);
        CHECK(widget->syncs == 1 && widget->shownLevel == 1 && notified == 1);

        // 둘 다 같으면 생략한다. 최상위 값 전체 쓰기는 기준 값을 위해 getter를 부르지 않는다(같은
        // 값 판정의 한 번만).
        uint32 calls = 0;
        widget->counter = &calls;
        REQUIRE(PathWrite(fixture.registry, fixture.access, object, level.View(), fixture.Int(1)));
        CHECK(widget->syncs == 1 && notified == 1 && calls == 1);
        widget->counter = nullptr;

        // 생성 setter도 같다.
        REQUIRE(widget->title.TryAssign("same"));
        REQUIRE(widget->shownTitle.TryAssign("other"));
        String same(allocator);
        REQUIRE(same.TryAssign("same"));
        REQUIRE(widget->SetTitle(same));
        CHECK(widget->syncs == 2 && widget->shownTitle.View() == "same" && notified == 2);
        REQUIRE(widget->SetTitle(same));
        CHECK(widget->syncs == 2 && notified == 2);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 파생 객체의 쓰기도 상속 getter·setter를 지난다: 메모리와 같은 값이어도 getter가 다르면 기반의
// Apply가 출처를 맞추고, setter 없는 원소 쓰기는 getter 값을 기준으로 붙는다.
TEST(FieldGetter_DerivedWritesUseInheritedAccessors) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto child = fixture.Make<GetterWidgetChild>();
        REQUIRE(!child.Handle().IsNull());
        const ObjectHandle object = child.Handle();
        GetterWidget* widget = fixture.Get(object);
        REQUIRE(widget);
        Diverge(*widget);

        PropertyPathBuffer level = fixture.Parse("level");
        REQUIRE(PathWrite(fixture.registry, fixture.access, object, level.View(), fixture.Int(1)));
        CHECK(widget->syncs == 1 && widget->shownLevel == 1);

        PropertyPathBuffer element = fixture.Parse("items[2]");
        REQUIRE(
            PathWrite(fixture.registry, fixture.access, object, element.View(), fixture.Int(7)));
        CHECK(widget->items.Size() == 3 && widget->items[0] == 10 && widget->items[2] == 7);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 등록은 getter를 setter와 같이 제한한다: Registry 참조를 담는 필드(강한 참조·참조 배열·참조
// struct)와 path 없는 필드의 getter는 InvalidArgument다.
TEST(FieldGetter_RegistrationRejectsReferenceGetters) {
    SystemAllocator allocator;
    const TypeSchema& schema = GeneratedType<NotifyHolder>::Schema();
    const RuntimeTypeOps generated = GeneratedType<NotifyHolder>::Ops();
    const FieldGetterFunction dummy =
        +[](const Object&, void*, Allocator&) noexcept -> Result<void> {
        return Result<void>::Success();
    };
    struct Case {
        const char* name;
        bool dropPath;
        ErrorCode expected;
    };

    const Case cases[] = {{"target", false, ErrorCode::InvalidArgument},
                          {"members", false, ErrorCode::InvalidArgument},
                          {"point", false, ErrorCode::InvalidArgument},
                          {"ratio", true, ErrorCode::InvalidArgument},
                          {"ratio", false, ErrorCode::None}};
    for (const Case& item : cases) {
        TypeRegistry types(allocator);
        REQUIRE(GeneratedType<NotifyModel>::Register(types));
        REQUIRE(GeneratedType<NotifyKind>::Register(types));
        REQUIRE(GeneratedType<NotifyPoint>::Register(types));
        REQUIRE(GeneratedType<NotifySlot>::Register(types));
        Array<RuntimeFieldOps> fields(allocator);
        for (const RuntimeFieldOps& field : generated.fields) {
            REQUIRE(fields.TryPushBack(field));
        }

        bool found = false;
        for (const FieldSchema& schemaField : schema.fields) {
            if (StringView(schemaField.name.Data(), schemaField.name.Size()) !=
                StringView(item.name)) {
                continue;
            }

            for (RuntimeFieldOps& field : fields) {
                if (field.fieldId == schemaField.id) {
                    field.getter = dummy;
                    if (item.dropPath) {
                        field.path = nullptr;
                    }

                    found = true;
                }
            }
        }

        REQUIRE(found);
        RuntimeTypeOps ops = GeneratedType<NotifyHolder>::Ops();
        ops.fields = fields.View();
        CHECK(ErrorOf(types.Register(schema, Move(ops))) == item.expected);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace field_getter_tests_file
