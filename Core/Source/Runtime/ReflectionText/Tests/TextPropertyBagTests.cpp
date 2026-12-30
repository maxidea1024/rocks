#include "TextAssignTestSupport.h"
#include "TextTestSupport.h"

#include <ReflectionTestFixtures/InstancedStructFixture.generated.h>
#include <ReflectionTestFixtures/MapFixture.generated.h>
#include <ReflectionTestFixtures/PropertyBagFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Guid.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/ValueText.h>
#include <Platform/Thread.h>
#include <ReflectionText/TextJson.h>
#include <ReflectionText/TextLines.h>
#include <ReflectionText/TextVisit.h>

// 리플렉션 B9n3b PropertyBag의 텍스트·JSON 시험이다(Docs/Design/ReflectionExtensions.ko.md 28.5절,
// fixture ReflectionTestFixtures/PropertyBagFixture.h): 명령행 `f=bag(<이름>:<형식>[=<값>],…)`의
// 서술·값(같은 이름의 현재 id 재사용·이름에서 만든 결정적 id·값 옮기기·`bag()` 비우기), 멤버 대입
// `f.m=v`, 원소·Map 값·정적 배열·struct 멤버 자리, 거부 진단(문법·모르는 철자·중첩 컨테이너·중복
// 이름·컨테이너·struct 값·모르는 타입·enum 이름·개수 상한·ReadOnly), 값 텍스트 왕복, 줄 출력 왕복,
// JSON `descs`·`values` 왕복과 가져오기 규칙, ReadOnly 비교, 값 순회의 Instanced(배치 ID, 빈 이름).
using namespace rocks;
namespace text_property_bag_tests_file {

using namespace rocks::reflection_text;
using reflection_fixture::InstancedPoint;
using reflection_fixture::MapColor;
using reflection_fixture::PropertyBagHolder;
using rocks::test::assign::Set;

namespace {

// PropertyBagHolder 객체 Registry다(소멸: Registry → 배치 거두기 → 등록 → 타입).
struct BagObjects {
    BagObjects() noexcept
        : types(system), registration(types, system), objects(system, types, {0x5042, 1}),
          access(objects.OwnerAccess()), diagnostics(system) {
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    ~BagObjects() noexcept {
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
        CHECK(types.PropertyBags().Collect());
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    RootRef<PropertyBagHolder> Make() noexcept {
        auto created = objects.NewObject<PropertyBagHolder>(
            access, GeneratedType<PropertyBagHolder>::Schema().id);
        CHECK(created);
        return created ? Move(created.Value()) : RootRef<PropertyBagHolder>{};
    }

    Result<void> Apply(const AssignmentTarget& target, Span<const TextAssignment> inputs) noexcept {
        diagnostics.Clear();
        auto prepared = PrepareAssignments(target, inputs, options, diagnostics);
        if (!prepared) {
            return Result<void>::Failure(prepared.Error());
        }

        auto published = prepared.Value().Publish();
        return published ? Result<void>::Success() : Result<void>::Failure(published.Error());
    }

    Result<void> Apply(ObjectHandle object, Span<const TextAssignment> inputs) noexcept {
        return Apply(AssignmentTarget::Live(objects, access, object), inputs);
    }

    // 줄 텍스트('\n'으로 끝나는 `<경로>=<값>` 줄들)를 대입 묶음으로 넣는다.
    Result<void> ApplyLines(const AssignmentTarget& target, StringView lines) noexcept {
        Array<TextAssignment> inputs(system);
        usize start = 0;
        for (usize index = 0; index < lines.ByteCount(); ++index) {
            if (lines.Data()[index] != '\n') {
                continue;
            }

            TextAssignment assignment;
            const StringView line(lines.Data() + start, index - start);
            start = index + 1;
            if (!MakeTextAssignment(line, static_cast<uint32>(inputs.Size()), assignment)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto pushed = inputs.TryPushBack(assignment); !pushed) {
                return pushed;
            }
        }

        return Apply(target, inputs.View());
    }

    Result<void> Import(ObjectHandle object, StringView json) noexcept {
        JsonDocument document(system);
        if (!document.Parse(json).Succeeded()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        diagnostics.Clear();
        auto imported = ImportJson(document.Root(), AssignmentTarget::Live(objects, access, object),
                                   options, diagnostics);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        auto published = imported.Value().Publish();
        return published ? Result<void>::Success() : Result<void>::Failure(published.Error());
    }

    Result<void> Export(ObjectHandle object, StringBuilderBase& out) noexcept {
        out.Clear();
        JsonWriter writer(out);
        if (auto written =
                ExportJson(AssignmentTarget::Live(objects, access, object), writer, options);
            !written) {
            return written;
        }

        return writer.Finish();
    }

    template <class Edit>
    void With(ObjectHandle object, Edit&& edit) noexcept {
        auto borrowed = objects.Resolve<PropertyBagHolder>(access, object);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        edit(*value.Value());
    }

    SystemAllocator system;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry objects;
    ObjectAccessContext access;
    TextDiagnostics diagnostics;
    TextCodecOptions options;
};

// 읽을 수 없는 묶음 정수 값의 표시다(시험 값은 모두 0 이상).
constexpr int64 UnreadableBagNumber = -1;
// 이름에서 만든 id와 다른 ReadOnly 묶음 서술 id다.
constexpr Guid LockedCountId{0x524f, 1};
// 이름에서 만든 id와 다른 일반 묶음 서술 id다(줄·JSON id 보존 시험).
constexpr Guid CustomCountId{0x5155, 7};

int64 BagNumber(const PropertyBag& bag, StringView name) noexcept {
    auto read = bag.GetInt64(name);
    CHECK(read);
    return read ? read.Value() : UnreadableBagNumber;
}

// out 뒤에 MapColor의 형식 철자 `Enum<TypeId 텍스트>`를 붙인다(enum은 TypeId로만 적는다).
void AppendColorSpelling(String& out) noexcept {
    char text[::rocks::detail::GuidTextBytes];
    const Span<const char> id =
        ::rocks::detail::FormatGuidText(GeneratedType<MapColor>::Id(), text);
    REQUIRE(out.TryAppend("Enum<"));
    REQUIRE(out.TryAppend(StringView(id.Data(), id.Size())));
    REQUIRE(out.TryAppend(">"));
}

TextAssignment SetText(StringView path, StringView value, uint32 source = 0) noexcept {
    return TextAssignment{AssignmentKind::Set, path, value, source};
}

// out 뒤에 id의 Guid 텍스트(compact면 하이픈 없는 32자)를 붙인다.
void AppendIdText(Guid id, bool compact, String& out) noexcept {
    char text[::rocks::detail::GuidTextBytes];
    const Span<const char> formatted = ::rocks::detail::FormatGuidText(id, text);
    for (const char c : formatted) {
        if (compact && c == '-') {
            continue;
        }

        REQUIRE(out.TryAppend(StringView(&c, 1)));
    }
}

// Count(이름과 다른 id CustomCountId, Int32 = 5)·Plain(이름의 id, Bool) 서술의 묶음을 bag에 둔다.
void DescribeCustomIds(BagObjects& fixture, PropertyBag& bag) noexcept {
    PropertyBagPropertyDesc descs[2] = {PropertyBagPropertyDesc(fixture.system),
                                        PropertyBagPropertyDesc(fixture.system)};
    descs[0].id = CustomCountId;
    REQUIRE(descs[0].name.TryAssign("Count"));
    descs[0].valueType = PropertyBagPropertyType::Int32;
    descs[1].id = PropertyBagLayouts::IdFromName("Plain");
    REQUIRE(descs[1].name.TryAssign("Plain"));
    descs[1].valueType = PropertyBagPropertyType::Bool;
    REQUIRE(bag.AddProperties(fixture.types, fixture.system,
                              Span<const PropertyBagPropertyDesc>(descs, 2)));
    REQUIRE(bag.SetInt64("Count", 5));
}

// 다른 스레드에서 struct 값 대상(PropertyBagHost)에 묶음을 대입한다.
struct OffThreadBagApply {
    BagObjects* fixture = nullptr;
    const TypeLease* lease = nullptr;
    reflection_fixture::PropertyBagHost* host = nullptr;
    ErrorCode error = ErrorCode::None;
    usize diagnostics = 0;

    static void Run(void* user) noexcept {
        auto& self = *static_cast<OffThreadBagApply*>(user);
        const TextAssignment input[] = {Set("bag", "bag(Fresh:Int32=2)")};
        auto applied = self.fixture->Apply(
            AssignmentTarget::Value(self.fixture->objects, self.fixture->access, *self.lease,
                                    self.host, self.fixture->system),
            input);
        self.error = applied ? ErrorCode::None : applied.Error();
        self.diagnostics = self.fixture->diagnostics.Count();
    }
};

OffThreadBagApply ApplyBagOffThread(BagObjects& fixture, const TypeLease& lease,
                                    reflection_fixture::PropertyBagHost& host) noexcept {
    OffThreadBagApply worker;
    worker.fixture = &fixture;
    worker.lease = &lease;
    worker.host = &host;
    platform::Thread thread;
    if (thread.Start(&OffThreadBagApply::Run, &worker) != platform::ThreadStatus::Success ||
        thread.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("PropertyBag text test thread failed");
    }

    return worker;
}

// 값 순회에서 field 이름 자리의 Instanced·Absent 사건과 묶음 멤버 Count의 값을 적는다.
class BagVisitor final : public ValueVisitor {
public:
    explicit BagVisitor(Allocator& allocator) noexcept
        : field(allocator), instancedName(allocator) {
    }

    Result<void> BeginStruct() noexcept override {
        return Result<void>::Success();
    }

    Result<void> EndStruct() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Field(StringView name, const FieldSchema&, uint32) noexcept override {
        return field.TryAssign(name);
    }

    Result<void> Value(const FieldValue& value) noexcept override {
        if (field.View() == "Count") {
            count = value.signedInteger;
        }

        return Result<void>::Success();
    }

    Result<void> Absent() noexcept override {
        spareAbsent = spareAbsent || field.View() == "spare";
        return Result<void>::Success();
    }

    Result<void> Bytes(Span<const uint8>) noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginArray(usize) noexcept override {
        return Result<void>::Success();
    }

    Result<void> EndArray() noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginSet(usize) noexcept override {
        return Result<void>::Success();
    }

    Result<void> EndSet() noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginMap(usize) noexcept override {
        return Result<void>::Success();
    }

    Result<void> MapKey(const FieldValue&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> EndMap() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Instanced(TypeId type, StringView toolName) noexcept override {
        if (field.View() != "value") {
            return Result<void>::Success();
        }

        ++instancedCount;
        instancedType = type;
        return instancedName.TryAssign(toolName);
    }

    String field;
    String instancedName;
    TypeId instancedType{};
    usize instancedCount = 0;
    int64 count = UnreadableBagNumber;
    bool spareAbsent = false;
};

} // namespace

// 명령행: `bag(...)`가 서술과 값(escape된 `,` 포함)을 주고 같은 묶음의 멤버 대입이 새 배치로
// 풀린다(struct 멤버·Array·Map 컨테이너 멤버). 새 이름의 id는 이름에서 결정적이고(대소문자 무시),
// 같은 이름의 현재 서술 id는 이어 쓴다(값이 옮겨진다). `BAG()`는 비운다.
TEST(TextPropertyBag_CommandLineSetsDescsAndValues) {
    BagObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    String bag(fixture.system);
    REQUIRE(bag.TryAssign("bag(Count:Int32=5,Label:String=a\\,b,Speeds:Array<Float32>,Color:"));
    AppendColorSpelling(bag);
    REQUIRE(bag.TryAppend("=Green,Point:Struct<InstancedPoint>,Lookup:Map<UInt32,String>)"));
    const TextAssignment inputs[] = {SetText("value", bag.View()), Set("value.point.x", "7", 1),
                                     Set("value.Speeds", "1.5,2", 2),
                                     Set("value.lookup", "1:x,2:y", 3)};
    REQUIRE(fixture.Apply(object, inputs));
    fixture.With(object, [](PropertyBagHolder& holder) noexcept {
        const PropertyBag& value = holder.value;
        REQUIRE(value.Descs().Size() == 6);
        const PropertyBagPropertyDesc* count = value.FindDescByName("count");
        REQUIRE(count);
        CHECK(count->name.View() == "Count");
        CHECK(count->id == PropertyBagLayouts::IdFromName("COUNT"));
        CHECK(count->id != PropertyBagLayouts::IdFromName("Label"));
        CHECK(BagNumber(value, "Count") == 5);
        auto label = value.GetString("Label");
        CHECK(label && label.Value() == "a,b");
        auto color = value.GetEnum("Color", GeneratedType<MapColor>::Id());
        CHECK(color && color.Value() == static_cast<int64>(MapColor::Green));
        auto point = value.GetStruct("Point", TypeIdOf<InstancedPoint>());
        REQUIRE(point);
        CHECK(static_cast<const InstancedPoint*>(point.Value())->x == 7);
        auto speeds = value.GetArray("Speeds");
        CHECK(speeds && speeds.Value().Num() == 2);
        auto lookup = value.GetMap("Lookup");
        CHECK(lookup && lookup.Value().Num() == 2);
    });

    // 이름을 바꿔 id가 이름에서 온 값과 다르게 둔다 — 같은 이름(대소문자 무시)이면 그 id를 쓴다.
    fixture.With(object, [&](PropertyBagHolder& holder) noexcept {
        REQUIRE(holder.value.RenameProperty(fixture.types, fixture.system, "Count", "Total"));
    });
    const TextAssignment again[] = {Set("value", "bag(TOTAL:Int32,Fresh:Bool=true)")};
    REQUIRE(fixture.Apply(object, again));
    fixture.With(object, [](PropertyBagHolder& holder) noexcept {
        const PropertyBag& value = holder.value;
        REQUIRE(value.Descs().Size() == 2);
        const PropertyBagPropertyDesc* total = value.FindDescByName("total");
        REQUIRE(total);
        CHECK(total->name.View() == "TOTAL");
        CHECK(total->id == PropertyBagLayouts::IdFromName("Count"));
        CHECK(BagNumber(value, "Total") == 5);
        const PropertyBagPropertyDesc* fresh = value.FindDescByName("Fresh");
        REQUIRE(fresh);
        CHECK(fresh->id == PropertyBagLayouts::IdFromName("fresh"));
        auto flag = value.GetBool("Fresh");
        CHECK(flag && flag.Value());
    });

    const TextAssignment clear[] = {Set("value", "BAG()")};
    REQUIRE(fixture.Apply(object, clear));
    fixture.With(object, [](PropertyBagHolder& holder) noexcept { CHECK(holder.value.IsEmpty()); });
}

// 원소(끝 추가)·Map 값(삽입)·정적 배열 원소·struct 멤버 자리의 `bag(...)`과 그 멤버 대입이다.
TEST(TextPropertyBag_ElementPositions) {
    BagObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    const TextAssignment inputs[] = {Set("list", ""),
                                     Set("list[0]", "bag(A:Int32=1)", 1),
                                     Set("list[0].a", "4", 2),
                                     Set("table[3]", "bag(B:Bool=true)", 3),
                                     Set("fixed[1]", "bag(C:UInt8=200)", 4),
                                     Set("host.bag", "bag(D:Float64=0.5)", 5),
                                     Set("host.bag.d", "1.5", 6),
                                     Set("host.count", "3", 7)};
    REQUIRE(fixture.Apply(object, inputs));
    fixture.With(object, [](PropertyBagHolder& holder) noexcept {
        REQUIRE(holder.list.Size() == 1);
        CHECK(BagNumber(holder.list[0], "A") == 4);
        const PropertyBag* entry = holder.table.Find(3u);
        REQUIRE(entry);
        auto flag = entry->GetBool("B");
        CHECK(flag && flag.Value());
        CHECK(holder.fixed[0].IsEmpty());
        CHECK(BagNumber(holder.fixed[1], "C") == 200);
        auto d = holder.host.bag.GetFloat64("D");
        CHECK(d && d.Value() == 1.5);
        CHECK(holder.host.count == 3u);
    });
}

// 거부는 진단이고 대상은 그대로다.
TEST(TextPropertyBag_RejectionsAreDiagnostics) {
    BagObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    struct Case {
        const char* path;
        const char* value;
        TextDiagnosticCode code;
    };

    const Case cases[] = {
        {"value", "Count:Int32", TextDiagnosticCode::InvalidValue},
        {"value", "bag(Count:Int32", TextDiagnosticCode::InvalidValue},
        {"value", "bag(Count)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(:Int32)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(Count:Int33)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(L:Array<Array<Int32>>)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(M:Map<Int32>)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(A:Int32,a:Bool)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(L:Array<Int32>=1)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(P:Struct<InstancedPoint>=1)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(N:Int32<InstancedPoint>)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(P:Struct)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(N:Int32=abc)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(P:Struct<NoSuchStruct>)", TextDiagnosticCode::UnknownType},
        {"value", "bag(P:Struct<00000000000000000000000000000abc>)",
         TextDiagnosticCode::UnknownType},
        {"value", "bag(P:Struct<PropertyBagHolder>)", TextDiagnosticCode::InvalidValue},
        {"value", "bag(C:Enum<MapColor>)", TextDiagnosticCode::InvalidValue},
        {"list", "bag()", TextDiagnosticCode::InvalidValue},
        {"locked", "bag(A:Int32)", TextDiagnosticCode::ReadOnly}};
    for (const Case& entry : cases) {
        const TextAssignment input[] = {Set(entry.path, entry.value)};
        auto applied = fixture.Apply(object, input);
        CHECK(!applied && applied.Error() == ErrorCode::InvalidArgument);
        REQUIRE(fixture.diagnostics.Count() >= 1);
        CHECK(fixture.diagnostics.Get(0).code == entry.code);
    }

    // 서술 개수 상한은 maxElements다(OutOfRange).
    fixture.options.maxElements = 1;
    const TextAssignment many[] = {Set("value", "bag(A:Int32,B:Int32)")};
    auto refused = fixture.Apply(object, many);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    REQUIRE(fixture.diagnostics.Count() >= 1);
    CHECK(fixture.diagnostics.Get(0).code == TextDiagnosticCode::OutOfRange);
    fixture.options = TextCodecOptions{};

    fixture.With(object, [](PropertyBagHolder& holder) noexcept {
        CHECK(holder.value.IsEmpty() && holder.list.IsEmpty() && holder.locked.IsEmpty());
    });
}

// 값 텍스트 왕복(ParseTextValue·FormatTextValue): 값이 있는 항목만 `=값`을 쓰고 마지막 값의 `,`도
// escape한다. 같은 텍스트의 거부는 빈 값으로 돌아온다.
TEST(TextPropertyBag_ValueTextRoundTrips) {
    SystemAllocator allocator;
    rocks::test::text::TextSetup setup(allocator);
    auto holder = setup.types.Acquire(GeneratedType<PropertyBagHolder>::Schema().id);
    REQUIRE(holder);
    {
        TextCodecContext context(setup.types, setup.options, setup.diagnostics, allocator);
        const TextSlot field = rocks::test::text::SlotOf(context, holder.Value(), "value");
        CHECK(rocks::test::text::RoundTrip(context, field, "bag()"));
        CHECK(rocks::test::text::RoundTrip(context, field,
                                           "bag(Count:Int32=5,Point:Struct<InstancedPoint>,"
                                           "Speeds:Set<Float32>,Label:String=a\\,b)"));
        CHECK(rocks::test::text::RoundTrip(context, field,
                                           "Bag(count:int32=5,LOOKUP:map<uint32,string>)",
                                           "bag(count:Int32=5,LOOKUP:Map<UInt32,String>)"));
        String color(allocator);
        REQUIRE(color.TryAssign("bag(Color:"));
        AppendColorSpelling(color);
        REQUIRE(color.TryAppend("=Blue)"));
        CHECK(rocks::test::text::RoundTrip(context, field, color.View()));

        const TextSlot element = rocks::test::text::SlotOf(context, holder.Value(), "table[2]");
        CHECK(rocks::test::text::RoundTrip(context, element, "bag(B:Bool=true)"));
        CHECK(rocks::test::text::Rejects(context, element, "bag(B:Bool=maybe)",
                                         TextDiagnosticCode::InvalidValue));
        CHECK(rocks::test::text::Rejects(context, field, "bag(P:Struct<Nope>)",
                                         TextDiagnosticCode::UnknownType));
        // 이름 검사(빈 이름·대소문자 무시 중복)는 값 텍스트를 읽을 때 한다(배치 만들기 전).
        CHECK(rocks::test::text::Rejects(context, field, "bag(A:Int32,a:Bool)",
                                         TextDiagnosticCode::InvalidValue));
        CHECK(rocks::test::text::Rejects(context, field, "bag(:Int32)",
                                         TextDiagnosticCode::InvalidValue));
    }

    holder.Value() = TypeLease{};
}

// 줄 출력: 묶음은 `f=bag(이름:형식,…)`(값 없이) 뒤 멤버 줄이고 비어 있으면 `f=bag()`다. 줄을 새
// staged 객체에 넣어 다시 쓰면 같은 줄이다.
TEST(TextPropertyBag_LinesRoundTrip) {
    BagObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    String bag(fixture.system);
    REQUIRE(bag.TryAssign("bag(Count:Int32=5,Color:"));
    AppendColorSpelling(bag);
    REQUIRE(bag.TryAppend("=Red,Point:Struct<InstancedPoint>,Speeds:Array<Float32>)"));
    const TextAssignment inputs[] = {
        SetText("value", bag.View()),        Set("value.Point.y", "-2", 1),
        Set("value.Speeds", "0.5", 2),       Set("list[0]", "bag(A:Int32=1)", 3),
        Set("table[3]", "bag()", 4),         Set("fixed[1]", "bag(C:String=hi)", 5),
        Set("host.bag", "bag(D:UInt8=9)", 6)};
    REQUIRE(fixture.Apply(object, inputs));

    String lines(fixture.system);
    REQUIRE(ExportLines(AssignmentTarget::Live(fixture.objects, fixture.access, object), lines,
                        fixture.options));
    String header(fixture.system);
    REQUIRE(header.TryAssign("value=bag(Count:Int32,Color:"));
    AppendColorSpelling(header);
    REQUIRE(header.TryAppend(",Point:Struct<InstancedPoint>,Speeds:Array<Float32>)\n"));
    const auto has = [&](StringView expected) noexcept {
        return lines.View().Contains(expected, StringComparison::CaseSensitive);
    };
    CHECK(has(header.View()));
    CHECK(has("value.Count=5\n") && has("value.Color=Red\n") && has("value.Point.y=-2\n"));
    CHECK(has("value.Speeds=0.5\n"));
    CHECK(has("spare=bag()\n") && has("locked=bag()\n") && has("fixed[0]=bag()\n"));
    CHECK(has("list[0]=bag(A:Int32)\nlist[0].A=1\n"));
    CHECK(has("table[3]=bag()\n") && has("fixed[1].C=hi\n") && has("host.bag.D=9\n"));

    ConstructionContext transaction(fixture.objects, fixture.access);
    auto created =
        transaction.Create<PropertyBagHolder>(GeneratedType<PropertyBagHolder>::Schema().id);
    REQUIRE(created);
    const AssignmentTarget staged = AssignmentTarget::Staged(transaction, created.Value());
    REQUIRE(fixture.ApplyLines(staged, lines.View()));
    String again(fixture.system);
    REQUIRE(ExportLines(staged, again, fixture.options));
    CHECK(again.View() == lines.View());
    transaction.Rollback();
}

// JSON: 비어 있음은 null, 값은 `{"descs":[…],"values":{…}}`이고 새 객체에 import하면 다시 쓴
// 텍스트가 같다. null·`{}`은 비우고, `values`만 있으면 현재 배치에 합치며(빈 묶음이면
// InvalidValue), 모르는 키·모르는 형식 단어는 InvalidValue다. id 없는 서술은 이름의 id를 받는다.
TEST(TextPropertyBag_JsonRoundTripAndImportRules) {
    BagObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    String bag(fixture.system);
    REQUIRE(bag.TryAssign("bag(Count:Int32=5,Color:"));
    AppendColorSpelling(bag);
    REQUIRE(bag.TryAppend("=Blue,Point:Struct<InstancedPoint>,Lookup:Map<UInt32,String>)"));
    const TextAssignment inputs[] = {SetText("value", bag.View()), Set("value.Point.x", "7", 1),
                                     Set("value.Lookup", "4:four", 2),
                                     Set("list[0]", "bag(A:Int32=1)", 3),
                                     Set("table[3]", "bag()", 4)};
    REQUIRE(fixture.Apply(object, inputs));
    StringBuilder<4096> text(fixture.system);
    REQUIRE(fixture.Export(object, text));
    // 필드 순서·공백은 writer 규칙이라 토큰만 본다.
    const auto has = [&](StringView expected) noexcept {
        return text.View().Contains(expected, StringComparison::CaseSensitive);
    };
    CHECK(has("\"descs\"") && has("\"values\"") && has("\"typeObject\"") &&
          has("\"InstancedPoint\"") && has("\"container\"") && has("\"keyType\"") &&
          has("\"Map\"") && has("null"));

    auto copy = fixture.Make();
    REQUIRE(fixture.Import(copy.Handle(), text.View()));
    StringBuilder<4096> again(fixture.system);
    REQUIRE(fixture.Export(copy.Handle(), again));
    CHECK(again.View() == text.View());
    fixture.With(copy.Handle(), [](PropertyBagHolder& holder) noexcept {
        CHECK(BagNumber(holder.value, "Count") == 5);
        const PropertyBagPropertyDesc* point = holder.value.FindDescByName("Point");
        CHECK(point && point->id == PropertyBagLayouts::IdFromName("point"));
    });

    // values만: 현재 배치에 합친다(다른 멤버는 그대로).
    REQUIRE(fixture.Import(object, "{\"value\":{\"values\":{\"Count\":8}}}"));
    fixture.With(object, [](PropertyBagHolder& holder) noexcept {
        CHECK(BagNumber(holder.value, "Count") == 8);
        CHECK(holder.value.Descs().Size() == 4);
    });

    // id 없는 서술은 이름의 id, descs 뒤 values는 새 배치에 쓴다.
    REQUIRE(fixture.Import(
        object,
        "{\"spare\":{\"descs\":[{\"name\":\"Z\",\"type\":\"Int32\"}],\"values\":{\"z\":3}}}"));
    fixture.With(object, [](PropertyBagHolder& holder) noexcept {
        const PropertyBagPropertyDesc* z = holder.spare.FindDescByName("Z");
        REQUIRE(z);
        CHECK(z->id == PropertyBagLayouts::IdFromName("z"));
        CHECK(BagNumber(holder.spare, "Z") == 3);
    });

    REQUIRE(fixture.Import(object, "{\"value\":null,\"spare\":{}}"));
    fixture.With(object, [](PropertyBagHolder& holder) noexcept {
        CHECK(holder.value.IsEmpty() && holder.spare.IsEmpty());
    });

    const char* const rejected[] = {
        "{\"spare\":{\"values\":{\"A\":1}}}",
        "{\"spare\":{\"descs\":[],\"extra\":1}}",
        "{\"spare\":{\"descs\":[{\"name\":\"Z\",\"type\":\"Int99\"}]}}",
        "{\"spare\":{\"descs\":[{\"name\":\"Z\",\"type\":\"Int32\",\"color\":1}]}}",
        R"({"spare":{"descs":[{"name":"Z","type":"Int32"},{"name":"z","type":"Bool"}]}})",
        "{\"spare\":1}"};
    for (const char* json : rejected) {
        auto refused = fixture.Import(object, json);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
        REQUIRE(fixture.diagnostics.Count() >= 1);
        CHECK(fixture.diagnostics.Get(0).code == TextDiagnosticCode::InvalidValue);
    }

    fixture.With(object, [](PropertyBagHolder& holder) noexcept { CHECK(holder.spare.IsEmpty()); });
}

// ReadOnly 묶음: 같은 서술·값의 대입은 무동작(같은 이름의 id 재사용으로 같은 배치)이고 다른 값·
// 형식·이름 철자·멤버 쓰기는 ReadOnly 진단이며, 같은 객체의 JSON 왕복은 성공한다.
TEST(TextPropertyBag_ReadOnlyComparesContent) {
    BagObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    fixture.With(object, [&](PropertyBagHolder& holder) noexcept {
        PropertyBagPropertyDesc desc(fixture.system);
        desc.id = LockedCountId;
        REQUIRE(desc.name.TryAssign("Count"));
        desc.valueType = PropertyBagPropertyType::Int32;
        REQUIRE(holder.locked.AddProperties(fixture.types, fixture.system,
                                            Span<const PropertyBagPropertyDesc>(&desc, 1)));
        REQUIRE(holder.locked.SetInt64("Count", 3));
    });

    const TextAssignment same[] = {Set("locked", "bag(Count:Int32=3)")};
    REQUIRE(fixture.Apply(object, same));
    CHECK(fixture.diagnostics.Count() == 0);

    // 이름 철자(대소문자)가 다르면 개명이라 다른 서술이다.
    const TextAssignment changed[][1] = {{Set("locked", "bag(Count:Int32=4)")},
                                         {Set("locked", "bag(Count:Int64=3)")},
                                         {Set("locked", "bag(count:Int32=3)")},
                                         {Set("locked.Count", "4")}};
    for (const auto& input : changed) {
        auto refused = fixture.Apply(object, input);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
        REQUIRE(fixture.diagnostics.Count() >= 1);
        CHECK(fixture.diagnostics.Get(0).code == TextDiagnosticCode::ReadOnly);
    }

    StringBuilder<4096> text(fixture.system);
    REQUIRE(fixture.Export(object, text));
    REQUIRE(fixture.Import(object, text.View()));
    fixture.With(object, [](PropertyBagHolder& holder) noexcept {
        CHECK(BagNumber(holder.locked, "Count") == 3);
        const PropertyBagPropertyDesc* count = holder.locked.FindDescByName("Count");
        CHECK(count && count->id == LockedCountId);
    });
}

// 값 순회: 묶음은 Instanced(배치 struct ID, 빈 이름) 뒤 배치 struct이고 비어 있으면 Absent다.
TEST(TextPropertyBag_VisitReportsLayout) {
    BagObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    const TextAssignment inputs[] = {Set("value", "bag(Count:Int32=6)")};
    REQUIRE(fixture.Apply(object, inputs));
    TypeId layout{};
    fixture.With(object, [&](PropertyBagHolder& holder) noexcept {
        layout = PropertyBagLayouts::TypeIdOf(holder.value.Descs());
    });

    BagVisitor visitor(fixture.system);
    REQUIRE(VisitValues(AssignmentTarget::Live(fixture.objects, fixture.access, object), visitor,
                        fixture.options));
    CHECK(visitor.instancedCount == 1);
    CHECK(visitor.instancedType == layout && layout != TypeId{});
    CHECK(visitor.instancedName.IsEmpty());
    CHECK(visitor.count == 6);
    CHECK(visitor.spareAbsent);
}

// 서술 id 보존(리뷰 I2): 이름에서 만든 id와 다른 id는 줄에 `이름#id`로 쓰고, 줄·JSON을 새 객체에
// 넣으면 id와 배치 TypeId가 같다. 명령행 `#id`는 32자 표기도 받고 0·잘못된 id는 InvalidValue다
// (JSON 0 id도).
TEST(TextPropertyBag_LinesAndJsonKeepDescIds) {
    BagObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    TypeId layout{};
    fixture.With(object, [&](PropertyBagHolder& holder) noexcept {
        DescribeCustomIds(fixture, holder.value);
        layout = PropertyBagLayouts::TypeIdOf(holder.value.Descs());
    });

    String lines(fixture.system);
    REQUIRE(ExportLines(AssignmentTarget::Live(fixture.objects, fixture.access, object), lines,
                        fixture.options));
    String header(fixture.system);
    REQUIRE(header.TryAssign("value=bag(Count#"));
    AppendIdText(CustomCountId, false, header);
    REQUIRE(header.TryAppend(":Int32,Plain:Bool)\n"));
    CHECK(lines.View().Contains(header.View(), StringComparison::CaseSensitive));

    const auto checkIds = [&](ObjectHandle copy) noexcept {
        fixture.With(copy, [&](PropertyBagHolder& holder) noexcept {
            const PropertyBagPropertyDesc* count = holder.value.FindDescByName("Count");
            REQUIRE(count);
            CHECK(count->id == CustomCountId);
            CHECK(PropertyBagLayouts::TypeIdOf(holder.value.Descs()) == layout);
            CHECK(BagNumber(holder.value, "Count") == 5);
        });
    };
    auto fromLines = fixture.Make();
    REQUIRE(fixture.ApplyLines(
        AssignmentTarget::Live(fixture.objects, fixture.access, fromLines.Handle()), lines.View()));
    checkIds(fromLines.Handle());

    StringBuilder<4096> json(fixture.system);
    REQUIRE(fixture.Export(object, json));
    auto fromJson = fixture.Make();
    REQUIRE(fixture.Import(fromJson.Handle(), json.View()));
    checkIds(fromJson.Handle());

    String compact(fixture.system);
    REQUIRE(compact.TryAssign("bag(X#"));
    AppendIdText(CustomCountId, true, compact);
    REQUIRE(compact.TryAppend(":Int32=1)"));
    const TextAssignment explicitId[] = {SetText("spare", compact.View())};
    REQUIRE(fixture.Apply(object, explicitId));
    fixture.With(object, [](PropertyBagHolder& holder) noexcept {
        const PropertyBagPropertyDesc* x = holder.spare.FindDescByName("X");
        CHECK(x && x->id == CustomCountId);
    });

    const char* const badIds[] = {"bag(X#00000000-0000-0000-0000-000000000000:Int32)",
                                  "bag(X#zz:Int32)", "bag(X#:Int32)"};
    for (const char* text : badIds) {
        const TextAssignment input[] = {Set("spare", text)};
        auto refused = fixture.Apply(object, input);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
        REQUIRE(fixture.diagnostics.Count() >= 1);
        CHECK(fixture.diagnostics.Get(0).code == TextDiagnosticCode::InvalidValue);
    }

    auto zero = fixture.Import(object, R"({"spare":{"descs":[{"id":"00000000-0000-0000-0000-)"
                                       R"(000000000000","name":"Z","type":"Int32"}]}})");
    CHECK(!zero && zero.Error() == ErrorCode::InvalidArgument);
    REQUIRE(fixture.diagnostics.Count() >= 1);
    CHECK(fixture.diagnostics.Get(0).code == TextDiagnosticCode::InvalidValue);
}

// 값 텍스트의 escape·이름·대상 표기(리뷰 S8): 값의 `\;`, 키가 아닌 값의 `:`(그대로), 마지막 값의
// 끝 `\`, `,`·공백이 든 이름, 32자 TypeId(출력은 36자), 참조 형식(Object·SoftObject·Class).
// 클래스가 아닌 Class 대상은 InvalidValue다.
TEST(TextPropertyBag_ValueTextEscapesAndReferenceTypes) {
    SystemAllocator allocator;
    rocks::test::text::TextSetup setup(allocator);
    auto holder = setup.types.Acquire(GeneratedType<PropertyBagHolder>::Schema().id);
    REQUIRE(holder);
    {
        TextCodecContext context(setup.types, setup.options, setup.diagnostics, allocator);
        const TextSlot field = rocks::test::text::SlotOf(context, holder.Value(), "value");
        CHECK(rocks::test::text::RoundTrip(context, field, "bag(A:String=a\\;b,B:String=C:\\x)"));
        CHECK(rocks::test::text::RoundTrip(context, field, "bag(A:String=x\\)"));
        CHECK(rocks::test::text::RoundTrip(context, field, "bag(my\\, name:Int32=1)"));
        CHECK(rocks::test::text::RoundTrip(
            context, field,
            "bag(O:Object<MapKeyBase>,S:SoftObject<MapKeyBase>,C:Class<MapKeyBase>)"));

        String compact(allocator);
        REQUIRE(compact.TryAssign("bag(C:Enum<"));
        AppendIdText(GeneratedType<MapColor>::Id(), true, compact);
        REQUIRE(compact.TryAppend(">=Red)"));
        String expected(allocator);
        REQUIRE(expected.TryAssign("bag(C:"));
        AppendColorSpelling(expected);
        REQUIRE(expected.TryAppend("=Red)"));
        CHECK(rocks::test::text::RoundTrip(context, field, compact.View(), expected.View()));

        CHECK(rocks::test::text::Rejects(context, field, "bag(C:Class<InstancedPoint>)",
                                         TextDiagnosticCode::InvalidValue));
        CHECK(rocks::test::text::Rejects(context, field, "bag(O:Object<InstancedPoint>)",
                                         TextDiagnosticCode::InvalidValue));
    }

    holder.Value() = TypeLease{};
}

// 생성 스레드 밖의 새 배치(리뷰 I1): 경로 연산의 WrongThread는 값 진단이 아니라 대입 묶음의
// 실패다. 배치가 등록된 뒤에는 다른 스레드 대입도 된다.
TEST(TextPropertyBag_OffThreadNewLayoutFails) {
    BagObjects fixture;
    auto lease = fixture.types.AcquireValueType(
        GeneratedType<reflection_fixture::PropertyBagHost>::Schema().id, TypeKind::Struct);
    REQUIRE(lease);
    reflection_fixture::PropertyBagHost host;
    const OffThreadBagApply refused = ApplyBagOffThread(fixture, lease.Value(), host);
    CHECK(refused.error == ErrorCode::WrongThread);
    CHECK(refused.diagnostics == 0);
    CHECK(host.bag.IsEmpty());

    const TextAssignment input[] = {Set("bag", "bag(Fresh:Int32=1)")};
    REQUIRE(fixture.Apply(AssignmentTarget::Value(fixture.objects, fixture.access, lease.Value(),
                                                  &host, fixture.system),
                          input));
    host.bag.Reset();
    const OffThreadBagApply accepted = ApplyBagOffThread(fixture, lease.Value(), host);
    CHECK(accepted.error == ErrorCode::None);
    CHECK(BagNumber(host.bag, "Fresh") == 2);
    host.bag.Reset();
    lease.Value().Reset();
}

// JSON Map MergeByKey(28.5절): `descs`가 있는 항목은 서술을 통째로 바꾸고 `values`만 있는 항목은
// 지금 배치에 합친다.
TEST(TextPropertyBag_JsonMapMergeByKey) {
    BagObjects fixture;
    auto root = fixture.Make();
    const ObjectHandle object = root.Handle();
    const TextAssignment inputs[] = {Set("table[3]", "bag(B:Bool=true,C:Int32=4)"),
                                     Set("table[5]", "bag(E:Int32=1)", 1)};
    REQUIRE(fixture.Apply(object, inputs));
    fixture.options.mapMerge = MapMergeMode::MergeByKey;
    REQUIRE(fixture.Import(object, R"({"table":{"3":{"values":{"C":9}},)"
                                   R"("5":{"descs":[{"name":"F","type":"Int32"}]}}})"));
    fixture.With(object, [](PropertyBagHolder& holder) noexcept {
        const PropertyBag* merged = holder.table.Find(3u);
        REQUIRE(merged);
        CHECK(merged->Descs().Size() == 2 && BagNumber(*merged, "C") == 9);
        auto flag = merged->GetBool("B");
        CHECK(flag && flag.Value());
        const PropertyBag* replaced = holder.table.Find(5u);
        REQUIRE(replaced);
        CHECK(replaced->Descs().Size() == 1 && replaced->FindDescByName("F") != nullptr);
    });
}

} // namespace text_property_bag_tests_file
