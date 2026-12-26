#include "TextAssignTestSupport.h"

#include <ReflectionTestFixtures/GetterFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <ReflectionText/TextJson.h>
#include <ReflectionText/TextLines.h>
#include <ReflectionText/TextVisit.h>

// 텍스트 export·방문의 getter 경유 시험이다(Docs/Design/ChangeNotification.ko.md CN-D25): JSON·한
// 줄 텍스트 내보내기와 값 순회가 getter 값(메모리와 다른 출처)을 내고, getter 필드마다 getter를 한
// 번만 부른다(walker가 최상위 필드를 한 번 분리해 그 상자를 걷는다 — 원소마다 부르지 않는다).
using namespace rocks;
namespace text_getter_tests_file {

using namespace rocks::reflection_text;
using reflection_fixture::GetterWidget;

namespace {

// getter 필드 수다(level·title·items·corners·doubled·scores·range·payload).
constexpr uint32 GetterFields = 8;

struct GetterObjects {
    GetterObjects() noexcept
        : types(system), registration(types, system), objects(system, types, {0x54474554, 1}),
          access(objects.OwnerAccess()) {
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    ~GetterObjects() noexcept {
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    // 메모리와 출처가 다른 위젯을 만든다(items 메모리 {1,2} / 출처 {10,20,30}, title "memory" /
    // "shown"). counter는 getter 호출 수를 센다.
    RootRef<GetterWidget> Make(uint32& counter) noexcept {
        auto created =
            objects.NewObject<GetterWidget>(access, GeneratedType<GetterWidget>::Schema().id);
        CHECK(created);
        if (!created) {
            return RootRef<GetterWidget>{};
        }

        auto borrow = objects.ResolveForWrite<GetterWidget>(access, created.Value().Handle());
        CHECK(borrow);
        if (borrow) {
            GetterWidget* widget = borrow.Value().Get().Value();
            CHECK(widget->title.TryAssign("memory") && widget->shownTitle.TryAssign("shown"));
            CHECK(widget->items.TryPushBack(1) && widget->items.TryPushBack(2));
            CHECK(widget->shownItems.TryPushBack(10) && widget->shownItems.TryPushBack(20) &&
                  widget->shownItems.TryPushBack(30));
            // 담긴 struct의 멤버 줄은 출처에만 있다(한 줄 export의 담긴 타입 resolver가 상자를
            // 본다).
            CHECK(widget->shownPayload.Emplace<reflection_fixture::ValidRange>(types, system));
            widget->shownPayload.Get<reflection_fixture::ValidRange>()->high = 9;
            widget->counter = &counter;
        }

        return Move(created.Value());
    }

    SystemAllocator system;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry objects;
    ObjectAccessContext access;
    TextCodecOptions options;
};

bool Contains(StringView text, StringView part) noexcept {
    return text.Contains(part, StringComparison::CaseSensitive);
}

// 값 순회의 단일 값 수를 센다(정수 30이 나오면 출처의 items를 걸었다).
struct CountingVisitor : ValueVisitor {
    uint32 values = 0;
    bool sawShownItem = false;

    Result<void> BeginStruct() noexcept override {
        return Result<void>::Success();
    }

    Result<void> EndStruct() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Field(StringView, const FieldSchema&, uint32) noexcept override {
        return Result<void>::Success();
    }

    Result<void> Value(const FieldValue& value) noexcept override {
        ++values;
        sawShownItem =
            sawShownItem || (value.kind == ValueKind::Int32 && value.signedInteger == 30);
        return Result<void>::Success();
    }

    Result<void> Absent() noexcept override {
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

    Result<void> Instanced(TypeId, StringView) noexcept override {
        return Result<void>::Success();
    }
};

} // namespace

TEST(TextGetter_ExportAndVisitUseGetterOncePerField) {
    GetterObjects fixture;
    uint32 calls = 0;
    auto root = fixture.Make(calls);
    const AssignmentTarget target =
        AssignmentTarget::Live(fixture.objects, fixture.access, root.Handle());

    StringBuilder<> json(fixture.system);
    JsonWriter writer(json);
    REQUIRE(ExportJson(target, writer, fixture.options));
    REQUIRE(writer.Finish());
    CHECK(calls == GetterFields);
    CHECK(Contains(json.View(), "\"shown\"") && !Contains(json.View(), "\"memory\""));
    CHECK(Contains(json.View(), "30"));

    calls = 0;
    String lines(fixture.system);
    REQUIRE(ExportLines(target, lines, fixture.options));
    CHECK(calls == GetterFields);
    CHECK(Contains(lines.View(), "shown") && !Contains(lines.View(), "memory"));
    CHECK(Contains(lines.View(), "payload") && Contains(lines.View(), "high"));

    calls = 0;
    CountingVisitor visitor;
    REQUIRE(VisitValues(target, visitor, fixture.options));
    CHECK(calls == GetterFields);
    CHECK(visitor.sawShownItem);
}

namespace {

// 이름만 보고 값은 받지 않는다.
struct NamesOnlyVisitor final : CountingVisitor {
    uint32 fields = 0;

    Result<void> Field(StringView, const FieldSchema&, uint32) noexcept override {
        ++fields;
        return Result<void>::Success();
    }

    bool WantsValue() noexcept override {
        return false;
    }
};

} // namespace

// 받는 쪽이 원하지 않는 값은 getter도 부르지 않는다.
TEST(TextGetter_UnwantedValuesDoNotCallGetters) {
    GetterObjects fixture;
    uint32 calls = 0;
    auto root = fixture.Make(calls);
    const AssignmentTarget target =
        AssignmentTarget::Live(fixture.objects, fixture.access, root.Handle());
    NamesOnlyVisitor visitor;
    REQUIRE(VisitValues(target, visitor, fixture.options));
    CHECK(visitor.fields >= GetterFields);
    CHECK(visitor.values == 0);
    CHECK(calls == 0);
}

} // namespace text_getter_tests_file
