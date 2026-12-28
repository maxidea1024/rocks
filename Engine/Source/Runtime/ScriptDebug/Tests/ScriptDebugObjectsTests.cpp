#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Engine/Engine.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBag.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/PropertyBagFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ScriptDebug/ScriptDebugObjects.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 엔진 객체의 필드 보기와 바꾸기 시험이다(Docs/Design/SparksDebugger.ko.md 4.5절, DB4).
using namespace rocks;
namespace script_debug_objects_tests_file {

using reflection_fixture::AssignHolder;
using reflection_fixture::AssignPoint;
using reflection_fixture::AssignTarget;
using reflection_fixture::PropertyBagHolder;

namespace {

struct Fixture {
    Fixture() noexcept
        : types(allocator), registration(types, allocator), names(allocator), engine(allocator),
          session(allocator), reason(allocator), objects(allocator, engine, session),
          fields(allocator) {
        // 엔진 이벤트(CollisionEntered 등)의 인자 형은 World 모듈에 있다.
        ready =
            static_cast<bool>(names.Initialize()) &&
            static_cast<bool>(RegisterWorldTypes(registration)) &&
            static_cast<bool>(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
        if (ready) {
            RegistryOptions options;
            options.names = &names;
            auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                           ContextId{0x5344, 1}, options);
            ready = static_cast<bool>(made);
            if (ready) {
                registry = Move(made.Value());
                ready = static_cast<bool>(session.BindRegistry(*registry, registry->OwnerAccess(),
                                                               ScriptRegistryContext{}, reason));
            }
        }
    }

    ~Fixture() {
        fields.Clear();
        if (registry) {
            CHECK(registry->Shutdown(registry->OwnerAccess()).IsOk());
            CHECK(session.ReleaseRegistry(*registry).IsOk());
            registry.Reset();
        }

        CHECK(registration.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
        CHECK(types.Shutdown().IsOk());
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto made = registry->NewObject<T>(registry->OwnerAccess(), GeneratedType<T>::Schema().id);
        CHECK(static_cast<bool>(made));
        return made ? Move(made.Value()) : RootRef<T>{};
    }

    uint64 Handle(ObjectHandle object) noexcept {
        auto handle = session.Runtime()->Host().ToVm(object);
        CHECK(static_cast<bool>(handle));
        return handle ? handle.Value() : 0;
    }

    // object의 within 자리 자식을 fields에 읽는다.
    bool Read(uint64 object, StringView within = {}, uint32 first = 0,
              uint32 count = 100) noexcept {
        sparks::VmValueView owner;
        owner.bank = sparks::BytecodeBank::Ref;
        owner.type = "Object";
        owner.slots[0] = object;
        owner.count = 1;
        return static_cast<bool>(objects.Fields(owner, within, first, count, fields));
    }

    const ScriptDebugField* Find(StringView name) const noexcept {
        for (const ScriptDebugField& field : fields) {
            if (field.name.View() == name) {
                return &field;
            }
        }

        return nullptr;
    }

    // 필드 name의 타입과 값이 기대대로다. 아니면 실제 값을 남긴다.
    bool Is(StringView name, StringView type, StringView value, bool expandable = false) noexcept {
        const ScriptDebugField* const field = Find(name);
        if (field != nullptr && field->type.View() == type && field->value.View() == value &&
            field->expandable == expandable) {
            return true;
        }

        StringBuilder<256> note(allocator);
        note.AppendFormat("{}: {} = {} (expandable {})\n", name,
                          field != nullptr ? field->type.View() : StringView("<no field>"),
                          field != nullptr ? field->value.View() : StringView(),
                          field != nullptr && field->expandable);
        platform::WriteDiagnostic(note.View().Data(), note.View().ByteCount());
        return false;
    }

    bool Set(uint64 object, StringView path, StringView text) noexcept {
        reason.Clear();
        return objects.SetField(object, path, text, reason);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    Engine engine; // 초기화하지 않는다(시간 통지만 쓴다)
    UniquePtr<ObjectRegistry> registry;
    ScriptSession session;
    StringBuilder<256> reason;
    ScriptDebugObjects objects;
    Array<ScriptDebugField> fields;
    bool ready = false;
};

} // namespace

TEST(ScriptDebugObjects_ShowsEveryKindOfField) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto holder = fixture.Make<AssignHolder>();
    auto target = fixture.Make<AssignTarget>();
    const uint64 object = fixture.Handle(holder.Handle());
    const uint64 link = fixture.Handle(target.Handle());
    REQUIRE(fixture.Set(object, "Count", "7"));
    REQUIRE(fixture.Set(object, "Label", R"("a \"b\"")"));
    REQUIRE(fixture.Set(object, "Numbers", "1,2,3"));
    REQUIRE(fixture.Set(object, "Points[0]", "{}"));
    REQUIRE(fixture.Set(object, "Points[0].X", "4"));
    REQUIRE(fixture.Set(object, "Scores[\"left hand\"]", "12"));
    REQUIRE(fixture.Set(object, "Limit", "5"));
    REQUIRE(fixture.Set(object, "Kind", "AssignKindCurrent"));

    REQUIRE(fixture.Read(object));
    CHECK(fixture.Is("Count", "int32", "7"));
    CHECK(fixture.Is("Label", "string", R"("a \"b\"")"));
    CHECK(fixture.Is("Numbers", "Array<int32>", "3 items", true));
    CHECK(fixture.Is("Points", "Array<AssignPoint>", "1 item", true));
    CHECK(fixture.Is("Pair", "Array<AssignPoint>", "2 items", true));
    CHECK(fixture.Is("Tags", "Set<string>", "0 items"));
    CHECK(fixture.Is("Scores", "Map<string, int32>", "1 item", true));
    CHECK(fixture.Is("Limit", "int32?", "5"));
    CHECK(fixture.Is("Anchor", "AssignPoint?", "null"));
    // 엔진 struct의 멤버는 등록 스키마 순서(FieldId 순)다.
    CHECK(fixture.Is("Atom", "AssignAtom", "AssignAtom {B: 0, A: 0}", true));
    CHECK(fixture.Is("Inner", "AssignInner", "AssignInner {Fixed: 0, Point: {…}, Value: 0}", true));
    CHECK(fixture.Is("Kind", "Class<AssignKindBase>?", "AssignKindCurrent"));
    CHECK(fixture.Is("Peer", "AssignTarget?", "null"));
    CHECK(fixture.Is("Mixed", "AssignMixed", R"(AssignMixed {Weight: 0, Link: null, Note: ""})",
                     true));
    static_cast<void>(link);

    // 안쪽 자리다.
    REQUIRE(fixture.Read(object, "Points[0]"));
    CHECK(fixture.fields.Size() == 2);
    CHECK(fixture.Is("X", "int32", "4"));
    REQUIRE(fixture.Read(object, "Inner.Point"));
    CHECK(fixture.fields.Size() == 2);
    REQUIRE(fixture.Read(object, "Scores"));
    CHECK(fixture.fields.Size() == 1);
    CHECK(fixture.Is(R"(["left hand"])", "int32", "12"));
    // ASCII 밖의 글자와 이스케이프가 섞인 key도 이름에 그대로 나온다.
    REQUIRE(fixture.Set(object, "Scores[\"\uC67C\uC190 \\\"L\\\"\"]", "3"));
    REQUIRE(fixture.Read(object, "Scores"));
    CHECK(fixture.fields.Size() == 2);
    CHECK(fixture.Is("[\"\uC67C\uC190 \\\"L\\\"\"]", "int32", "3"));
    // 이름의 앞부분만 같은 자리는 아니다.
    REQUIRE(fixture.Read(object, "Inn"));
    CHECK(fixture.fields.IsEmpty());
}

// PropertyBag 멤버의 이름은 여러 byte 글자로 시작할 수 있다. 미리 보기와 펼친 줄이 그대로 적는다.
TEST(ScriptDebugObjects_ShowsNonAsciiBagNames) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto holder = fixture.Make<PropertyBagHolder>();
    {
        auto borrowed = fixture.registry->Resolve<PropertyBagHolder>(
            fixture.registry->OwnerAccess(), holder.Handle());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        PropertyBag& bag = value.Value()->value;
        PropertyBagPropertyDesc desc(fixture.allocator);
        desc.valueType = PropertyBagPropertyType::Int64;
        REQUIRE(desc.name.TryAssign("\uCCB4\uB825"));
        REQUIRE(bag.AddProperties(fixture.types, fixture.allocator,
                                  Span<const PropertyBagPropertyDesc>(&desc, 1)));
        REQUIRE(bag.SetInt64("\uCCB4\uB825", 3));
    }

    const uint64 object = fixture.Handle(holder.Handle());
    REQUIRE(fixture.Read(object));
    CHECK(fixture.Is("Value", "PropertyBag", "PropertyBag {\uCCB4\uB825: 3}", true));
    REQUIRE(fixture.Read(object, "Value"));
    CHECK(fixture.fields.Size() == 1);
    CHECK(fixture.Is("\uCCB4\uB825", "int64", "3"));
}

TEST(ScriptDebugObjects_ReadsOnlyTheAskedRange) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto holder = fixture.Make<AssignHolder>();
    const uint64 object = fixture.Handle(holder.Handle());
    REQUIRE(fixture.Set(object, "Numbers", "10,11,12,13,14"));
    REQUIRE(fixture.Read(object, "Numbers", 3, 10));
    CHECK(fixture.fields.Size() == 2);
    CHECK(fixture.Is("[3]", "int32", "13"));
    CHECK(fixture.Is("[4]", "int32", "14"));
    // 전체의 둘째 필드와 둘째부터 하나만 읽은 것이 같다.
    REQUIRE(fixture.Read(object));
    REQUIRE(fixture.fields.Size() > 2);
    const ScriptDebugField second = Move(fixture.fields[1]);
    REQUIRE(fixture.Read(object, {}, 1, 1));
    CHECK(fixture.fields.Size() == 1);
    CHECK(
        fixture.Is(second.name.View(), second.type.View(), second.value.View(), second.expandable));
    REQUIRE(fixture.Read(object, {}, 0, 0));
    CHECK(fixture.fields.IsEmpty());
}

// 객체 참조는 그 객체로 펼쳐지고, 사라진 객체는 그렇게 적힌다.
TEST(ScriptDebugObjects_FollowsReferences) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto holder = fixture.Make<AssignHolder>();
    auto target = fixture.Make<AssignTarget>();
    const uint64 object = fixture.Handle(holder.Handle());
    const uint64 link = fixture.Handle(target.Handle());
    {
        auto borrowed = fixture.registry->Resolve<AssignHolder>(fixture.registry->OwnerAccess(),
                                                                holder.Handle());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        value.Value()->peer = WeakObjectRef<AssignTarget>(target.Handle());
    }

    REQUIRE(fixture.Read(object));
    CHECK(fixture.Is("Peer", "AssignTarget?", "AssignTarget"));
    REQUIRE(fixture.Find("Peer") != nullptr);
    CHECK(fixture.Find("Peer")->object == link);
    StringBuilder<128> text(fixture.allocator);
    REQUIRE(fixture.objects.AppendReference("AssignTarget", link, text));
    CHECK(text.View() == "AssignTarget");

    target.Reset();
    REQUIRE(fixture.registry->Collect(fixture.registry->OwnerAccess()));
    text.Clear();
    REQUIRE(fixture.objects.AppendReference("AssignTarget", link, text));
    CHECK(text.View() == "<destroyed>");
    CHECK(fixture.Read(link));
    CHECK(fixture.fields.IsEmpty());
}

// 바꾸기는 엔진의 텍스트 대입이다: 읽기 전용 필드와 틀린 값은 까닭과 함께 거부되고 값이 그대로다.
TEST(ScriptDebugObjects_ChangesFieldsLikeTheConsole) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto holder = fixture.Make<AssignHolder>();
    const uint64 object = fixture.Handle(holder.Handle());
    CHECK(fixture.Set(object, "Inner.Point.Y", "-3"));
    CHECK(!fixture.Set(object, "Locked", "1"));
    CHECK(!fixture.reason.IsEmpty());
    CHECK(!fixture.Set(object, "Count", "many"));
    CHECK(!fixture.reason.IsEmpty());
    CHECK(!fixture.Set(object, "Nothing", "1"));
    CHECK(!fixture.Set(object, "Label", R"("open)"));
    CHECK(fixture.Set(object, "Limit", "3"));
    CHECK(fixture.Set(object, "Limit", "null"));
    CHECK(fixture.Set(object, "Kind", "AssignKindCurrent"));
    CHECK(fixture.Set(object, "Kind", "null"));
    REQUIRE(fixture.Read(object));
    CHECK(fixture.Is("Count", "int32", "0"));
    CHECK(fixture.Is("Limit", "int32?", "null"));
    CHECK(fixture.Is("Kind", "Class<AssignKindBase>?", "null"));
    REQUIRE(fixture.Read(object, "Inner.Point"));
    CHECK(fixture.Is("Y", "int32", "-3"));
}

// Sparks의 case 번호는 숨은 열거자를 뺀 순번이다.
TEST(ScriptDebugObjects_NamesEnumCases) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    StringBuilder<64> text(fixture.allocator);
    REQUIRE(fixture.objects.AppendEnumCase("TextQuality", 1, text));
    CHECK(text.View() == "High");
    uint64 number = 99;
    CHECK(fixture.objects.FindEnumCase("TextQuality?", "High", number));
    CHECK(number == 1);
    // Secret은 숨은 열거자다.
    CHECK(!fixture.objects.AppendEnumCase("TextQuality", 2, text));
    CHECK(!fixture.objects.FindEnumCase("TextQuality", "Secret", number));
    CHECK(!fixture.objects.AppendEnumCase("NoSuchEnum", 0, text));
}

} // namespace script_debug_objects_tests_file
