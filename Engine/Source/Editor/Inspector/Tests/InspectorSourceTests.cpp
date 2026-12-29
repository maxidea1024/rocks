#include "InspectorTestFixture.h"

#include "../Private/Editors/ValueEditorSupport.h"
#include "../Private/InspectorFieldLookup.h"

#include <Base/InitializerList.h>
#include <Base/Compiler.h>
#include <Localization/CodeTextId.h>
#include <Localization/MetadataTextId.h>
#include <Object/EditorDisplayText.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>

// Inspector 원본 시험이다(Docs/Design/RocksStrata 29.5절 ST6b1 — 창 없이 행·읽기): 노출만 행,
// 범주 순서(PrioritizeCategories)·묶음·숨김 범주·고급·DisplayOnly·ReadOnly(setter 없음) 읽기
// 전용·DisplayAfter·struct 펼침·FlattenStruct·범주 없는 필드의 타입 범주·컨테이너 없음, 키 규칙과
// 다시 지은 뒤 같은 키, 공통 조상 기준 타입, 대상 거르기(중복·문서 밖·문서 없음), 읽기(하나·여럿
// 같음·다름 Multiple·struct 멤버·값이 아닌 행·없는 행), 파괴된 대상의 읽기 실패 행.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_source_tests_file {

using editor::FieldHandle;
using editor::InspectorSource;
using editor::InspectorValueState;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::FrameSeconds;
using inspector_test_fixture::GermanTextContext;
using inspector_test_fixture::ShownText;
using world_fixture::InspectorProbeChildComponent;
using world_fixture::InspectorProbeComponent;
using world_fixture::InspectorProbeHidingComponent;

namespace {

// parent(0이면 루트)의 자식 표시 이름을 차례로 이어 붙인다("a,b,c").
void ChildNames(const InspectorSource& source, uint64 parent, String& out) noexcept {
    out.Clear();
    const uint32 count = parent == 0 ? source.RootCount() : source.ChildCount(parent);
    for (uint32 index = 0; index < count; ++index) {
        const uint64 key = parent == 0 ? source.RootKey(index) : source.ChildKey(parent, index);
        if (index != 0) {
            CHECK(out.TryAppend(",").IsOk());
        }

        CHECK(out.TryAppend(Describe(source, key).displayName.text.SourcePattern()).IsOk());
    }
}

// 모든 마디를 돌며 키 규칙(0 아님·고급 비트 없음·유일)을 본다.
void CheckKeys(const InspectorSource& source, uint64 parent, Array<uint64>& seen) noexcept {
    const uint32 count = parent == 0 ? source.RootCount() : source.ChildCount(parent);
    for (uint32 index = 0; index < count; ++index) {
        const uint64 key = parent == 0 ? source.RootKey(index) : source.ChildKey(parent, index);
        CHECK(key != 0);
        CHECK((key & ui::PropertyGridAdvancedKeyBit) == 0);
        for (const uint64 known : seen) {
            CHECK(known != key);
        }

        CHECK(seen.TryPushBack(key).IsOk());
        CheckKeys(source, key, seen);
    }
}

uint64 RootNamed(const InspectorSource& source, StringView name) noexcept {
    for (uint32 index = 0; index < source.RootCount(); ++index) {
        if (Describe(source, source.RootKey(index)).displayName.text.SourcePattern() == name) {
            return source.RootKey(index);
        }
    }

    return 0;
}

// schema에서 도구 이름이 tool인 필드 id다(없으면 CHECK 실패와 빈 Guid).
Guid FieldIdNamed(const TypeSchema& schema, StringView tool) noexcept {
    const usize index = editor::FindFieldByToolName(schema, tool);
    CHECK(index != TypeLease::NoField);
    return index != TypeLease::NoField ? schema.fields[index].id : Guid{};
}

} // namespace

TEST(InspectorSource_RowsFollowExposureAndCategories) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(source.HasBaseType());
    CHECK(source.BaseType() == GeneratedType<InspectorProbeComponent>::Id());

    // PrioritizeCategories의 Behavior가 첫 범주다. 숨김 범주 Internal·파생 범주 Child는 없다.
    REQUIRE(source.RootCount() > 0u);
    const uint64 behavior = source.RootKey(0);
    const ui::PropertyGridItem behaviorItem = Describe(source, behavior);
    CHECK(behaviorItem.kind == ui::PropertyGridItemKind::Category);
    CHECK(behaviorItem.displayName.text.SourcePattern() == StringView("Behavior"));
    CHECK(behaviorItem.persistId == StringView("InspectorProbeComponent/Behavior"));
    CHECK(RootNamed(source, "Internal") == 0);
    CHECK(RootNamed(source, "Child") == 0);
    const uint64 rendering = RootNamed(source, "Rendering");
    const uint64 typeCategory = RootNamed(source, "Inspector Probe Component");
    REQUIRE(rendering != 0);
    REQUIRE(typeCategory != 0);

    // 범주 안: 선언 순서와 DisplayAfter(acceleration은 speed 뒤), 배열 values는 머리 행(ST6b3b2),
    // 묶음 Limits는 첫 필드 자리.
    String names(fixture.allocator);
    ChildNames(source, behavior, names);
    CHECK(names.View() == StringView("Speed,Acceleration,Verbose,Fixed Limit,Limits,Values,Mode"));
    // 격자에 넘기는 이름·툴팁은 짓기 때 만든 Text다(Docs/Design/Localization 6.2절 "LZ5a3 구현
    // 규칙" LZ5a3a): 도움말이 툴팁이고, 도움말이 없으면 툴팁 없음(빈 Text)이다.
    const ui::PropertyGridItem speedItem = Describe(source, source.ChildKey(behavior, 0));
    CHECK(speedItem.displayName.text.SourcePattern() == StringView("Speed"));
    CHECK(speedItem.toolTip.text.SourcePattern() == StringView("Units per second."));
    CHECK(Describe(source, source.ChildKey(behavior, 1)).toolTip.text.IsEmpty());
    CHECK(behaviorItem.toolTip.text.IsEmpty() && behaviorItem.displayName.text.IsValid());
    CHECK(Describe(source, source.ChildKey(behavior, 2)).advanced);
    CHECK(!Describe(source, source.ChildKey(behavior, 0)).advanced);
    CHECK(Describe(source, source.ChildKey(behavior, 3)).readOnly);
    CHECK(!Describe(source, source.ChildKey(behavior, 0)).readOnly);

    // 묶음 → struct 펼침 마디 → 멤버(노출만, DisplayAfter로 step이 low 뒤, DisplayOnly 멤버 읽기
    // 전용).
    const uint64 limits = source.ChildKey(behavior, 4);
    CHECK(Describe(source, limits).kind == ui::PropertyGridItemKind::Group);
    CHECK(Describe(source, limits).persistId ==
          StringView("InspectorProbeComponent/Behavior|Limits"));
    REQUIRE(source.ChildCount(limits) == 1u);
    const uint64 range = source.ChildKey(limits, 0);
    CHECK(Describe(source, range).kind == ui::PropertyGridItemKind::Property);
    ChildNames(source, range, names);
    CHECK(names.View() == StringView("Low,Step,High,Ratio"));
    CHECK(Describe(source, source.ChildKey(range, 3)).readOnly);
    CHECK(!Describe(source, source.ChildKey(range, 0)).readOnly);
    CHECK(!Describe(source, source.ChildKey(range, 0)).advanced);
    CHECK(source.FindKey("InspectorProbeComponent/Behavior|Limits/range/low") ==
          source.ChildKey(range, 0));

    // Rendering: DisplayOnly 읽기 전용, FlattenStruct 멤버가 바깥 마디 없이 범주에.
    ChildNames(source, rendering, names);
    CHECK(names.View() == StringView("Brightness,Draw Count,Red,Green"));
    CHECK(Describe(source, source.ChildKey(rendering, 1)).readOnly);
    CHECK(Describe(source, source.ChildKey(rendering, 2)).persistId ==
          StringView("InspectorProbeComponent/Rendering/tint/red"));
    CHECK(source.FindKey("InspectorProbeComponent/Rendering/tint") == 0);

    // 범주 없는 필드는 선언 타입의 표시 이름 범주다.
    ChildNames(source, typeCategory, names);
    CHECK(names.View() == StringView("Note,Tag"));
    const ui::PropertyGridItem note = Describe(source, source.ChildKey(typeCategory, 0));
    CHECK(note.internalName == StringView("note"));
    CHECK(note.persistId == StringView("InspectorProbeComponent/Inspector Probe Component/note"));

    // 노출 없는 필드·숨김 범주 필드는 행이 없다. 배열은 머리 행이다(원소 0개).
    CHECK(source.FindKey("InspectorProbeComponent/Inspector Probe Component/notShown") == 0);
    CHECK(source.FindKey("InspectorProbeComponent/Internal/secret") == 0);
    const uint64 values = source.FindKey("InspectorProbeComponent/Behavior/values");
    CHECK(Describe(source, values).kind == ui::PropertyGridItemKind::ArrayHeader);
    CHECK(source.ChildCount(values) == 0u);

    Array<uint64> seen(fixture.allocator);
    CheckKeys(source, 0, seen);

    // 다시 지어도 같은 자리는 같은 키다(펼침이 이어진다 — 29.4절 2).
    const uint64 brightness = source.ChildKey(rendering, 0);
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(source.FindKey("InspectorProbeComponent/Rendering/brightness") == brightness);
    CHECK(RootNamed(source, "Rendering") == rendering);
}

// 열거자 선택지 표시 문구는 열거자 표시 이름 Text다(Docs/Design/Localization 6.2절 LZ5a3b2): 번역
// 문맥이면 번역 글자, 번역 없는 열거자는 원문, Hidden 열거자는 선택지가 없다. 선택지 값 글자는 원문
// 그대로다(검색·EnableIf 대조). Hidden 뒤의 열거자(Pause)도 제 열거자 id로 번역된다(선택지 번호가
// 아니라 열거자 번호로 Text를 짓는다). 선택지 도움말은 같은 열거자 번호의 EnumeratorHelp다(LZ5a3b3
// — 없으면 빈 Text).
TEST(InspectorSource_EnumOptionsAreEnumeratorTexts) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const Guid modeId = GeneratedType<world_fixture::InspectorProbeMode>::Id();
    auto mode = fixture.types.AcquireValueType(modeId, TypeKind::Enum);
    REQUIRE(mode.IsOk());
    editor::InspectorEnumOptions options(fixture.allocator);
    REQUIRE(editor::BuildEnumOptions(mode.Value().Enum(), options).IsOk());
    REQUIRE(options.texts.Size() == 3u);
    REQUIRE(options.views.Size() == 3u);
    REQUIRE(options.values.Size() == 3u);
    CHECK(options.views[0] == StringView("Idle"));
    CHECK(options.views[1] == StringView("Running"));
    CHECK(options.views[2] == StringView("Paused"));
    CHECK(options.values[0] == 0 && options.values[1] == 1 && options.values[2] == 3);
    for (usize index = 0; index < options.texts.Size(); ++index) {
        CHECK(options.texts[index].SourcePattern() == options.views[index]);
    }

    // 숨김 열거자는 선택지가 아니지만 이미 적힌 값의 이름은 나온다. 보통 값·모르는 값은 빈
    // 문구다.
    constexpr int64 HiddenValue = static_cast<int64>(world_fixture::InspectorProbeMode::Debug);
    CHECK(options.IndexOf(HiddenValue) == -1);
    auto hidden = editor::HiddenEnumeratorText(mode.Value().Enum(), HiddenValue);
    REQUIRE(hidden.IsOk());
    CHECK(hidden.Value().SourcePattern() == StringView("Debug"));
    for (const int64 value : {int64{0}, int64{1}, int64{3}, int64{99}}) {
        auto none = editor::HiddenEnumeratorText(mode.Value().Enum(), value);
        CHECK(none.IsOk() && none.Value().IsEmpty());
    }

    // 도움말은 열거자 번호의 EnumeratorHelp다(LZ5a3b3 — Hidden 뒤의 Pause는 열거자 3번).
    REQUIRE(options.helps.Size() == 3u);
    constexpr usize EnumeratorIndices[] = {0, 1, 3};
    for (usize index = 0; index < options.helps.Size(); ++index) {
        auto help = EnumeratorHelp(mode.Value().Enum(), EnumeratorIndices[index]);
        REQUIRE(help.IsOk());
        CHECK(options.helps[index].IsIdentical(help.Value()));
    }

    CHECK(options.helps[0].IsEmpty());
    CHECK(options.helps[1].SourcePattern() == StringView("The probe runs."));
    CHECK(options.helps[2].IsEmpty());

    const CatalogEntry entries[] = {
        {MetadataTextId(modeId, MetadataEnumeratorItem(1), MetadataTextKind::EnumeratorDisplayName),
         CodeTextSourceRevision("Running"), "Läuft"},
        {MetadataTextId(modeId, MetadataEnumeratorItem(3), MetadataTextKind::EnumeratorDisplayName),
         CodeTextSourceRevision("Paused"), "Pausiert"}};
    const TextContextSnapshot german = GermanTextContext(Span<const CatalogEntry>(entries));
    CHECK(ShownText(options.texts[0], german, fixture.allocator).View() == StringView("Idle"));
    CHECK(ShownText(options.texts[1], german, fixture.allocator).View() == StringView("Läuft"));
    CHECK(ShownText(options.texts[2], german, fixture.allocator).View() == StringView("Pausiert"));
}

// 이름 칸의 대상 이름은 Text다(Docs/Design/Localization 6.2절 LZ5a3b2): label 있는 Actor는 label
// 그대로(값), label 없는 Actor는 타입 표시 이름 번역, Component는 소유 Actor의 이름(47장 47.1절),
// 대상이 둘이면(같은 타입이어도) WrongContext.
TEST(InspectorSource_TargetNameIsText) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    const ObjectHandle actor = fixture.lastActor;
    const CatalogEntry entries[] = {
        {MetadataTextId(GeneratedType<InspectorProbeComponent>::Id(), Guid{},
                        MetadataTextKind::TypeDisplayName),
         CodeTextSourceRevision("Inspector Probe Component"), "Probe-Komponente"},
        {MetadataTextId(inspector_test_fixture::InspectorActor::StaticTypeId, Guid{},
                        MetadataTextKind::TypeDisplayName),
         CodeTextSourceRevision("Inspector Actor"), "Prüf-Actor"}};
    const TextContextSnapshot german = GermanTextContext(Span<const CatalogEntry>(entries));

    InspectorSource source(fixture.allocator);
    const ObjectHandle component[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(component)).IsOk());
    auto named = source.TargetName();
    REQUIRE(named.IsOk());
    CHECK(ShownText(named.Value(), german, fixture.allocator).View() == StringView("Prüf-Actor"));
    CHECK(source.NamedObject() == actor);

    const ObjectHandle bare[] = {actor};
    REQUIRE(source.SetTargets(fixture.Targets(bare)).IsOk());
    named = source.TargetName();
    REQUIRE(named.IsOk());
    CHECK(ShownText(named.Value(), german, fixture.allocator).View() == StringView("Prüf-Actor"));

    REQUIRE(fixture.world
                ->With<Actor>(actor, [](Actor& value) noexcept { return value.SetLabel("Hero"); })
                .IsOk());
    REQUIRE(source.SetTargets(fixture.Targets(bare)).IsOk());
    named = source.TargetName();
    REQUIRE(named.IsOk());
    CHECK(ShownText(named.Value(), german, fixture.allocator).View() == StringView("Hero"));

    const ObjectHandle other = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!other.IsNull());
    const ObjectHandle both[] = {probe, other};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(source.TargetName().Error() == ErrorCode::WrongContext);
    CHECK(source.NamedObject().IsNull());
}

// 클래스가 숨긴 부모 필드는 행이 없다(HideFields — EditorMetadata 2.12절). 여러 대상이면 하나라도
// 숨기는 클래스일 때 숨긴다. 기준 타입의 목록만 보면 부모와 함께 고를 때 다시 나타난다.
TEST(InspectorSource_HideFieldsOfTheTargetClass) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle hiding = fixture.MakeProbe<InspectorProbeHidingComponent>();
    REQUIRE(!parent.IsNull() && !hiding.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {hiding};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CHECK(source.FindKey("InspectorProbeHidingComponent/Behavior/acceleration") != 0);
    CHECK(source.FindKey("InspectorProbeHidingComponent/Behavior/speed") == 0);
    CHECK(source.FindKey("InspectorProbeHidingComponent/Behavior|Limits/range") == 0);
    CHECK(source.FindKey("InspectorProbeHidingComponent/Behavior|Limits/range/low") == 0);
    CHECK(source.FindKey("InspectorProbeHidingComponent/Rendering/brightness") != 0);
    CHECK(source.FindKey("InspectorProbeHidingComponent/Rendering/tint/red") == 0);

    const ObjectHandle both[] = {parent, hiding};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(source.BaseType() == GeneratedType<InspectorProbeComponent>::Id());
    CHECK(source.FindKey("InspectorProbeComponent/Behavior/acceleration") != 0);
    CHECK(source.FindKey("InspectorProbeComponent/Behavior/speed") == 0);

    const ObjectHandle base[] = {parent};
    REQUIRE(source.SetTargets(fixture.Targets(base)).IsOk());
    CHECK(source.FindKey("InspectorProbeComponent/Behavior/speed") != 0);
    CHECK(source.FindKey("InspectorProbeComponent/Rendering/tint/red") != 0);
}

// 행 이름·툴팁은 메타데이터 Text다(Docs/Design/Localization 6.2절 "LZ5a3 구현 규칙" LZ5a3b1): 번역
// 문맥으로 풀면 필드 이름·도움말, 범주·묶음 행(경로 id), struct 멤버, 범주 없는 필드의 타입 범주가
// 번역 글자다. 파생 대상의 상속 필드도 선언 타입 id라 같은 번역이다. 배열 원소 행은 번호 그대로이고
// 툴팁은 컨테이너 도움말이다. 번역이 없는 이름은 원문이다.
TEST(InspectorSource_RowNamesAreMetadataTexts) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeChildComponent>();
    REQUIRE(!probe.IsNull());
    REQUIRE(fixture.world
                ->With<InspectorProbeChildComponent>(
                    probe,
                    [](InspectorProbeChildComponent& value) noexcept {
                        if (auto pushed = value.values.TryPushBack(7); !pushed) {
                            return pushed;
                        }

                        return value.values.TryPushBack(8);
                    })
                .IsOk());

    auto probeType = fixture.types.Acquire(GeneratedType<InspectorProbeComponent>::Id());
    REQUIRE(probeType.IsOk());
    auto rangeType = fixture.types.AcquireValueType(
        GeneratedType<world_fixture::InspectorProbeRange>::Id(), TypeKind::Struct);
    REQUIRE(rangeType.IsOk());
    const TypeSchema& probeSchema = probeType.Value().Schema();
    const Guid probeId = GeneratedType<InspectorProbeComponent>::Id();
    const Guid rangeId = GeneratedType<world_fixture::InspectorProbeRange>::Id();
    const Guid speed = FieldIdNamed(probeSchema, "speed");
    const Guid values = FieldIdNamed(probeSchema, "values");
    const Guid low = FieldIdNamed(rangeType.Value().Schema(), "low");
    auto tintType = fixture.types.AcquireValueType(
        GeneratedType<world_fixture::InspectorProbeTint>::Id(), TypeKind::Struct);
    REQUIRE(tintType.IsOk());
    const Guid tintId = GeneratedType<world_fixture::InspectorProbeTint>::Id();
    const Guid red = FieldIdNamed(tintType.Value().Schema(), "red");
    const CatalogEntry entries[] = {
        {MetadataTextId(probeId, speed, MetadataTextKind::FieldDisplayName),
         CodeTextSourceRevision("Speed"), "Tempo"},
        {MetadataTextId(probeId, speed, MetadataTextKind::FieldHelp),
         CodeTextSourceRevision("Units per second."), "Einheiten pro Sekunde."},
        {MetadataTextId(probeId, values, MetadataTextKind::FieldHelp),
         CodeTextSourceRevision("Values to keep."), "Werte zum Behalten."},
        {MetadataTextId(rangeId, low, MetadataTextKind::FieldDisplayName),
         CodeTextSourceRevision("Low"), "Unten"},
        {MetadataTextId(probeId, Guid{}, MetadataTextKind::TypeDisplayName),
         CodeTextSourceRevision("Inspector Probe Component"), "Probe-Komponente"},
        {MetadataTextId(tintId, red, MetadataTextKind::FieldDisplayName),
         CodeTextSourceRevision("Red"), "Rot"},
        {CategoryTextId("Behavior"), CodeTextSourceRevision("Behavior"), "Verhalten"},
        {CategoryTextId("Behavior|Limits"), CodeTextSourceRevision("Limits"), "Grenzen"},
    };
    const TextContextSnapshot german = GermanTextContext(Span<const CatalogEntry>(entries));

    // 자식 대상 하나면 기준 타입은 자식이고 speed·values는 부모가 선언한 상속 필드다.
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(source.BaseType() == GeneratedType<InspectorProbeChildComponent>::Id());
    const uint64 behavior = source.FindKey("InspectorProbeChildComponent/Behavior");
    REQUIRE(behavior != 0);
    CHECK(
        ShownText(Describe(source, behavior).displayName.text, german, fixture.allocator).View() ==
        StringView("Verhalten"));

    const ui::PropertyGridItem speedItem =
        Describe(source, source.FindKey("InspectorProbeChildComponent/Behavior/speed"));
    CHECK(ShownText(speedItem.displayName.text, german, fixture.allocator).View() ==
          StringView("Tempo"));
    CHECK(ShownText(speedItem.toolTip.text, german, fixture.allocator).View() ==
          StringView("Einheiten pro Sekunde."));
    // 번역이 없는 이름은 원문이다.
    const ui::PropertyGridItem acceleration =
        Describe(source, source.FindKey("InspectorProbeChildComponent/Behavior/acceleration"));
    CHECK(ShownText(acceleration.displayName.text, german, fixture.allocator).View() ==
          StringView("Acceleration"));

    // 묶음 행은 경로 전체 id, struct 멤버는 struct 선언 id다.
    const uint64 limits = source.FindKey("InspectorProbeChildComponent/Behavior|Limits");
    REQUIRE(limits != 0);
    CHECK(ShownText(Describe(source, limits).displayName.text, german, fixture.allocator).View() ==
          StringView("Grenzen"));
    const uint64 lowRow = source.FindKey("InspectorProbeChildComponent/Behavior|Limits/range/low");
    REQUIRE(lowRow != 0);
    CHECK(ShownText(Describe(source, lowRow).displayName.text, german, fixture.allocator).View() ==
          StringView("Unten"));

    // 범주 자리 FlattenStruct 멤버는 그 struct 선언 id다.
    const uint64 redRow = source.FindKey("InspectorProbeChildComponent/Rendering/tint/red");
    REQUIRE(redRow != 0);
    CHECK(ShownText(Describe(source, redRow).displayName.text, german, fixture.allocator).View() ==
          StringView("Rot"));

    // 범주 없는 필드의 범주 행은 선언 타입(부모)의 표시 이름 Text다.
    const uint64 typeCategory = RootNamed(source, "Inspector Probe Component");
    REQUIRE(typeCategory != 0);
    CHECK(ShownText(Describe(source, typeCategory).displayName.text, german, fixture.allocator)
              .View() == StringView("Probe-Komponente"));

    // 배열 원소 행은 번호 그대로이고 툴팁은 컨테이너 필드 도움말이다.
    const uint64 valuesRow = source.FindKey("InspectorProbeChildComponent/Behavior/values");
    REQUIRE(valuesRow != 0);
    REQUIRE(source.ChildCount(valuesRow) == 2u);
    const ui::PropertyGridItem first = Describe(source, source.ChildKey(valuesRow, 0));
    CHECK(ShownText(first.displayName.text, german, fixture.allocator).View() == StringView("0"));
    CHECK(ShownText(first.toolTip.text, german, fixture.allocator).View() ==
          StringView("Werte zum Behalten."));

    // 원문 문맥에서는 원문 이름이다.
    const TextContextSnapshot sourceContext = TextContextSnapshot::Source();
    CHECK(ShownText(speedItem.displayName.text, sourceContext, fixture.allocator).View() ==
          StringView("Speed"));
}

TEST(InspectorSource_CommonBaseAndTargetFilter) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle child = fixture.MakeProbe<InspectorProbeChildComponent>();
    REQUIRE(!parent.IsNull());
    REQUIRE(!child.IsNull());

    InspectorSource source(fixture.allocator);
    // 자식만이면 자식 타입이 기준이고 파생 범주가 보인다.
    const ObjectHandle childOnly[] = {child};
    REQUIRE(source.SetTargets(fixture.Targets(childOnly)).IsOk());
    CHECK(source.BaseType() == GeneratedType<InspectorProbeChildComponent>::Id());
    CHECK(RootNamed(source, "Child") != 0);
    CHECK(source.FindKey("InspectorProbeChildComponent/Child/extra") != 0);

    // 자식·부모(그리고 중복·null)면 기준은 공통 조상(부모)이고 파생 필드는 없다.
    const ObjectHandle mixed[] = {child, parent, child, ObjectHandle{}};
    REQUIRE(source.SetTargets(fixture.Targets(mixed)).IsOk());
    CHECK(source.Targets().Size() == 2u);
    CHECK(source.Targets()[0] == child);
    CHECK(source.Targets()[1] == parent);
    CHECK(source.BaseType() == GeneratedType<InspectorProbeComponent>::Id());
    CHECK(RootNamed(source, "Child") == 0);
    CHECK(source.FindKey("InspectorProbeComponent/Behavior/speed") != 0);

    // 문서가 없거나 남은 대상이 없으면 빈 원본이다.
    REQUIRE(source.SetTargets({.document = nullptr, .objects = mixed}).IsOk());
    CHECK(source.RootCount() == 0u);
    CHECK(!source.HasBaseType());
    const ObjectHandle none[] = {ObjectHandle{}};
    REQUIRE(source.SetTargets(fixture.Targets(none)).IsOk());
    CHECK(source.RootCount() == 0u);
    CHECK(source.Targets().IsEmpty());
}

TEST(InspectorSource_ReadsSingleAndMultipleValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    fixture.WithProbe(first, [](InspectorProbeComponent& probe) noexcept {
        probe.speed = 7;
        probe.range.low = 5;
    });
    fixture.WithProbe(second, [](InspectorProbeComponent& probe) noexcept {
        probe.speed = 9;
        probe.range.low = 5;
    });

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {first};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const uint64 speed = source.FindKey("InspectorProbeComponent/Behavior/speed");
    REQUIRE(speed != 0);
    FieldValue value(fixture.allocator);
    FieldHandle handle = source.Handle(speed);
    CHECK(handle.IsValid());
    REQUIRE(handle.Field() != nullptr);
    CHECK(handle.Field()->value.kind == ValueKind::Int32);
    auto read = handle.Read(value);
    REQUIRE(read.IsOk());
    CHECK(read.Value() == InspectorValueState::Single);
    CHECK(value.signedInteger == 7);
    CHECK(!Describe(source, speed).undetermined);

    // 두 대상: speed는 다르고(Multiple — 값은 첫 대상) range.low는 같다.
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(Describe(source, speed).undetermined);
    read = source.Handle(speed).Read(value);
    REQUIRE(read.IsOk());
    CHECK(read.Value() == InspectorValueState::Multiple);
    CHECK(value.signedInteger == 7);
    const uint64 low = source.FindKey("InspectorProbeComponent/Behavior|Limits/range/low");
    REQUIRE(low != 0);
    CHECK(!Describe(source, low).undetermined);
    read = source.Handle(low).Read(value);
    REQUIRE(read.IsOk());
    CHECK(read.Value() == InspectorValueState::Single);
    CHECK(value.signedInteger == 5);

    // 값이 같아지면 ReadValues가 다름을 지운다.
    fixture.WithProbe(second, [](InspectorProbeComponent& probe) noexcept { probe.speed = 7; });
    source.ReadValues();
    CHECK(!Describe(source, speed).undetermined);

    // 값이 아닌 행(범주·struct)은 Unsupported, 없는 행은 NotFound다.
    const uint64 range = source.FindKey("InspectorProbeComponent/Behavior|Limits/range");
    REQUIRE(range != 0);
    CHECK(source.Handle(range).IsValid());
    CHECK(source.Handle(range).Read(value).Error() == ErrorCode::Unsupported);
    const uint64 behavior = RootNamed(source, "Behavior");
    CHECK(!source.Handle(behavior).IsValid());
    CHECK(source.Handle(behavior).Read(value).Error() == ErrorCode::Unsupported);
    CHECK(!source.Handle(1).IsValid());
    CHECK(source.Handle(1).Read(value).Error() == ErrorCode::NotFound);
    CHECK(FieldHandle().Read(value).Error() == ErrorCode::NotFound);
}

TEST(InspectorSource_DestroyedTargetRowIsReadOnly) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const uint64 speed = source.FindKey("InspectorProbeComponent/Behavior/speed");
    REQUIRE(speed != 0);
    CHECK(!Describe(source, speed).readOnly);

    // 대상 하나를 파괴하고 프레임을 넘기면 그 대상을 읽지 못한다 — 행은 읽기 전용이다(29.4절 3).
    REQUIRE(fixture.world->DestroyActor(fixture.lastActor).IsOk());
    REQUIRE(fixture.world->Tick(FrameSeconds).IsOk());
    source.ReadValues();
    CHECK(Describe(source, speed).readOnly);
    FieldValue value(fixture.allocator);
    CHECK(!source.Handle(speed).Read(value).IsOk());
    CHECK(source.Handle(speed).Set(value).Error() == ErrorCode::PermissionDenied);

    // 다시 고르면 파괴된 대상은 빠지고 읽기 전용이 풀린다.
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(source.Targets().Size() == 1u);
    CHECK(!Describe(source, source.FindKey("InspectorProbeComponent/Behavior/speed")).readOnly);
}

} // namespace inspector_source_tests_file

#endif
