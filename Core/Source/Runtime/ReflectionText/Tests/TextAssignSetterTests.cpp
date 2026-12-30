#include "TextAssignTestSupport.h"

#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <Object/FieldNotifications.h>
#include <ReflectionText/TextJson.h>

// 대입 묶음의 setter 경유 시험이다(Docs/Design/ChangeNotification.ko.md CN2b2 — CN-D14): 게시된
// 객체의 최상위 setter 필드 단위는 묶음 게시 뒤 setter로 넣는다 — 같은 필드의 대입 여럿(struct
// 멤버)은 setter 한 번(Apply 한 번·통지 한 번), ReadOnly setter 필드도 받는다, 옛 값은 단위의
// OldValue에 남는다, setter 없는 필드는 그대로 묶음 게시로 간다. JSON import도 같은 묶음이다.
using namespace rocks;
using namespace rocks::test::assign;
using reflection_fixture::NotifyWidget;

namespace text_assign_setter_tests_file {

namespace {

constexpr uint32 MaxRecorded = 16;

struct Recorder {
    Guid ids[MaxRecorded]{};
    uint32 count = 0;

    uint32 CountOf(Guid id) const noexcept {
        uint32 found = 0;
        for (uint32 index = 0; index < count; ++index) {
            found += ids[index] == id ? 1 : 0;
        }

        return found;
    }
};

Guid FieldIdOf(const char* name) noexcept {
    for (const FieldSchema& field : GeneratedType<NotifyWidget>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView(name)) {
            return field.id;
        }
    }

    return Guid{};
}

struct Watched {
    RootRef<NotifyWidget> root;
    Recorder recorder;
};

void Watch(Fixture& fixture, Watched& watched) noexcept {
    auto created = fixture.objects.NewObject<NotifyWidget>(
        fixture.Access(), GeneratedType<NotifyWidget>::Schema().id);
    REQUIRE(created);
    watched.root = Move(created.Value());
    auto subscribed = fixture.objects.TrySubscribeAll(
        fixture.Access(), watched.root.Handle(),
        FieldChangeDelegate::CreateLambda([&watched](ObjectHandle, Guid id) noexcept {
            REQUIRE(watched.recorder.count < MaxRecorded);
            watched.recorder.ids[watched.recorder.count++] = id;
        }));
    REQUIRE(subscribed);
}

} // namespace

// setter 단위: 문자열(Apply 한 번)·struct 멤버 둘(setter 한 번·통지 한 번)·ReadOnly setter 필드,
// setter 없는 필드(quiet — 묶음 게시, 통지 없는 필드). 옛 값은 OldValue에 남고 setter 결과는
// 성공이다.
TEST(TextAssignSetter_PublishGoesThroughSetters) {
    SystemAllocator system;
    Fixture fixture(system);
    Watched watched;
    Watch(fixture, watched);
    const ObjectHandle object = watched.root.Handle();

    const TextAssignment assignments[] = {Set("label", "Title"), Set("style.size", "18"),
                                          Set("style.font", "Mono"), Set("locked", "5"),
                                          Set("quiet", "3")};
    auto prepared = fixture.Prepare(object, Span<const TextAssignment>(assignments));
    REQUIRE(prepared);
    CHECK(fixture.diagnostics.Count() == 0);
    auto published = prepared.Value().Publish();
    REQUIRE(published);

    auto borrowed = fixture.objects.Resolve<NotifyWidget>(fixture.Access(), object);
    REQUIRE(borrowed);
    NotifyWidget* widget = borrowed.Value().Get().Value();
    CHECK(widget->label.View() == "Title" && widget->relayouts == 1);
    CHECK(widget->style.size == 18.0f && widget->style.font.View() == "Mono");
    CHECK(widget->locked == 5 && widget->quiet == 3);
    CHECK(watched.recorder.CountOf(FieldIdOf("label")) == 1);
    CHECK(watched.recorder.CountOf(FieldIdOf("style")) == 1);
    CHECK(watched.recorder.CountOf(FieldIdOf("locked")) == 1);
    CHECK(watched.recorder.count == 3);

    // label 단위의 옛 값은 빈 문자열이다(setter가 교환으로 가져갔다).
    bool sawLabel = false;
    for (usize index = 0; index < published.Value().UnitCount(); ++index) {
        const PropertyPath unit = published.Value().UnitPath(index);
        if (unit.steps.Size() == 1 && unit.steps[0].fieldId == FieldIdOf("label")) {
            sawLabel = true;
            FieldValue old(system);
            const PathStep step{FieldIdOf("label"), 0, PathSelector::None};
            REQUIRE(PathRead(fixture.objects, fixture.Access(),
                             PathTarget::Value(published.Value().OldValue(index)),
                             PropertyPath{Span<const PathStep>(&step, 1), {}}, old));
            CHECK(old.string.View().IsEmpty());
        }
    }

    CHECK(sawLabel);
}

// JSON import도 같은 묶음이라 setter 필드(ReadOnly 포함)를 setter로 넣는다.
TEST(TextAssignSetter_JsonImportGoesThroughSetters) {
    SystemAllocator system;
    Fixture fixture(system);
    Watched watched;
    Watch(fixture, watched);
    const ObjectHandle object = watched.root.Handle();

    JsonDocument document(system);
    REQUIRE(document.Parse(R"({"label": "Json", "locked": 9, "style": {"size": 4}})").Succeeded());
    fixture.diagnostics.Clear();
    auto imported = ImportJson(document.Root(),
                               AssignmentTarget::Live(fixture.objects, fixture.Access(), object),
                               fixture.options, fixture.diagnostics);
    REQUIRE(imported);
    CHECK(fixture.diagnostics.Count() == 0);
    auto published = imported.Value().Publish();
    REQUIRE(published);

    auto borrowed = fixture.objects.Resolve<NotifyWidget>(fixture.Access(), object);
    REQUIRE(borrowed);
    NotifyWidget* widget = borrowed.Value().Get().Value();
    CHECK(widget->label.View() == "Json" && widget->relayouts == 1);
    CHECK(widget->locked == 9 && widget->style.size == 4.0f);
    CHECK(watched.recorder.CountOf(FieldIdOf("style")) == 1);
}

// 섞인 묶음: setter 단위(label)와 setter 없는 값 단위(count·values — 묶음 게시)가 함께 게시되고
// 필드마다 한 번 알린다. 선택자 있는 setter 대입(stack 통째·scores Map 항목)도 최상위 단위 하나로
// 모인다. ReadOnly setter 필드에 같은 값을 대입하면 무동작이고 통지 없이 override 경로에 들어간다.
TEST(TextAssignSetter_MixedBatchSelectorsAndSameValue) {
    SystemAllocator system;
    Fixture fixture(system);
    Watched watched;
    Watch(fixture, watched);
    const ObjectHandle object = watched.root.Handle();

    const TextAssignment assignments[] = {Set("label", "Mixed"),  Set("count", "4"),
                                          Set("values", "1,2"),   Set("stack", "1,2,3"),
                                          Set("scores[4]", "40"), Set("locked", "0")};
    auto prepared = fixture.Prepare(object, Span<const TextAssignment>(assignments));
    REQUIRE(prepared);
    CHECK(fixture.diagnostics.Count() == 0);
    auto published = prepared.Value().Publish();
    REQUIRE(published);

    auto borrowed = fixture.objects.Resolve<NotifyWidget>(fixture.Access(), object);
    REQUIRE(borrowed);
    NotifyWidget* widget = borrowed.Value().Get().Value();
    CHECK(widget->label.View() == "Mixed" && widget->count == 4 && widget->values.Size() == 2);
    CHECK(widget->stack.Size() == 3 && widget->scores.Count() == 1 && widget->locked == 0);
    CHECK(watched.recorder.CountOf(FieldIdOf("label")) == 1);
    CHECK(watched.recorder.CountOf(FieldIdOf("count")) == 1);
    CHECK(watched.recorder.CountOf(FieldIdOf("values")) == 1);
    CHECK(watched.recorder.CountOf(FieldIdOf("stack")) == 1);
    CHECK(watched.recorder.CountOf(FieldIdOf("scores")) == 1);
    CHECK(watched.recorder.CountOf(FieldIdOf("locked")) == 0);
    bool lockedOverride = false;
    for (const PropertyPath& path : published.Value().OverridePaths()) {
        lockedOverride = lockedOverride || path.steps[0].fieldId == FieldIdOf("locked");
    }

    CHECK(lockedOverride);
}

// Prepare 뒤 객체가 Registry 쓰기로 바뀌면 setter 단위만 있는 묶음도 Busy이고 아무것도 바뀌지
// 않는다 (묶음 게시의 변경 표지 대조).
TEST(TextAssignSetter_SetterOnlyBatchIsBusyAfterChange) {
    SystemAllocator system;
    Fixture fixture(system);
    Watched watched;
    Watch(fixture, watched);
    const ObjectHandle object = watched.root.Handle();

    const TextAssignment assignments[] = {Set("label", "Late")};
    auto prepared = fixture.Prepare(object, Span<const TextAssignment>(assignments));
    REQUIRE(prepared);
    {
        auto lease = fixture.types.Acquire(GeneratedType<NotifyWidget>::Schema().id);
        REQUIRE(lease);
        PropertyPathBuffer path;
        REQUIRE(ParsePropertyPath(lease.Value(), "quiet", path));
        FieldValue value(system);
        value.kind = ValueKind::Int32;
        value.signedInteger = 9;
        REQUIRE(PathWrite(fixture.objects, fixture.Access(), object, path.View(), value));
    }

    auto published = prepared.Value().Publish();
    CHECK(!published && published.Error() == ErrorCode::Busy);
    auto borrowed = fixture.objects.Resolve<NotifyWidget>(fixture.Access(), object);
    REQUIRE(borrowed);
    CHECK(borrowed.Value().Get().Value()->label.View().IsEmpty());
}

// 앞 setter 단위의 Apply가 객체를 파괴 요청하면 뒤 setter 단위가 실패하고 Publish가 그 오류를
// 돌려준다(묻히지 않는다). 앞 단위는 남는다(부분 게시).
TEST(TextAssignSetter_LaterSetterFailureFailsPublish) {
    SystemAllocator system;
    Fixture fixture(system);
    Watched watched;
    Watch(fixture, watched);
    const ObjectHandle object = watched.root.Handle();

    auto borrowed = fixture.objects.Resolve<NotifyWidget>(fixture.Access(), object);
    REQUIRE(borrowed);
    NotifyWidget* widget = borrowed.Value().Get().Value();
    widget->destroyOnRelayout = true;
    const TextAssignment assignments[] = {Set("label", "Gone"), Set("locked", "5")};
    auto prepared = fixture.Prepare(object, Span<const TextAssignment>(assignments));
    REQUIRE(prepared);
    auto published = prepared.Value().Publish();
    CHECK(!published);
    CHECK(widget->label.View() == "Gone" && widget->relayouts == 1);
    CHECK(widget->locked == 0);
}
} // namespace text_assign_setter_tests_file
