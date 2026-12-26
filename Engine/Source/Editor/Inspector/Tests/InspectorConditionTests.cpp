#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Inspector/InspectorViewState.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <WorldTestFixtures/InspectorConditionFixture.generated.h>

// Inspector 편집 조건·숨김·범위·단위·검색·보기 기억 시험이다(Docs/Design/RocksStrata 29장 ST6c1
// 세부 10 — 창 없이): 인라인 토글 행(짝 bool 행 숨김, 바로·뒤집힌 식, 누름 Transaction 하나와
// 제목, 같은 값 생략, 여러 대상 섞임), EnableIf 꺼짐과 자식 꺼짐·명령 거부, ShowIf 숨김과 값이
// 바뀐 뒤 다시 짓기·섞임은 보임, 편집 위치 숨김, 숫자 칸 범위·단위 글자와 검색 글자, 보기 상태의
// 펼침·보기 설정 기억.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_condition_tests_file {

using editor::CommandIssue;
using editor::CommandStatus;
using editor::FieldHandle;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using editor::InspectorView;
using editor::InspectorViewState;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorConditionProbeComponent;

namespace {

constexpr StringView LimitRow = "InspectorConditionProbeComponent/Conditions/limit";
constexpr StringView UseLimitRow = "InspectorConditionProbeComponent/Conditions/useLimit";
constexpr StringView ScaleRow = "InspectorConditionProbeComponent/Conditions/scale";
constexpr StringView UseScaleRow = "InspectorConditionProbeComponent/Conditions/useScale";
constexpr StringView LockedRow = "InspectorConditionProbeComponent/Conditions/locked";
constexpr StringView BoundsRow = "InspectorConditionProbeComponent/Conditions/bounds";
constexpr StringView BoundsLowRow = "InspectorConditionProbeComponent/Conditions/bounds/low";
constexpr StringView WeightRow = "InspectorConditionProbeComponent/Conditions/weight";
constexpr StringView ExpertRow = "InspectorConditionProbeComponent/Conditions/expert";
constexpr StringView DetailRow = "InspectorConditionProbeComponent/Conditions/detail";
constexpr StringView ArchetypeRow = "InspectorConditionProbeComponent/Scope/archetypeOnly";
constexpr StringView InstanceRow = "InspectorConditionProbeComponent/Scope/instanceOnly";
constexpr StringView DistanceRow = "InspectorConditionProbeComponent/Units/distance";
constexpr StringView DurationRow = "InspectorConditionProbeComponent/Units/duration";
constexpr StringView OffsetRow = "InspectorConditionProbeComponent/Units/offset";

FieldValue BoolValue(Allocator& allocator, bool flag) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Bool;
    value.boolean = flag;
    return value;
}

FieldValue FloatValue(Allocator& allocator, float number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Float32;
    value.float32 = number;
    return value;
}

template <class Body>
void WithCondition(Fixture& fixture, ObjectHandle probe, Body&& body) noexcept {
    (void)fixture.world->With<InspectorConditionProbeComponent>(
        probe, [&](InspectorConditionProbeComponent& value) noexcept {
            body(value);
            return Result<void>::Success();
        });
}

bool UseLimit(Fixture& fixture, ObjectHandle probe) noexcept {
    bool flag = false;
    WithCondition(fixture, probe,
                  [&](InspectorConditionProbeComponent& value) noexcept { flag = value.useLimit; });
    return flag;
}

bool UseScale(Fixture& fixture, ObjectHandle probe) noexcept {
    bool flag = false;
    WithCondition(fixture, probe,
                  [&](InspectorConditionProbeComponent& value) noexcept { flag = value.useScale; });
    return flag;
}

// 원소 칸의 숫자 상자 글자다(스핀이 보이는 글자).
StringView SpinText(const ui::NumericEntryBox& entry) noexcept {
    return entry.Spin() != nullptr && entry.Spin()->Editor() != nullptr
               ? entry.Spin()->Editor()->GetText()
               : StringView{};
}

// 기본 공장 등록부와 시험 셰이퍼다.
struct Editors {
    explicit Editors(Fixture& fixture) noexcept : registry(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(registry).IsOk();
        if (made) {
            shaper = made.Value();
        }
    }

    InspectorValueEditors registry;
    SharedPtr<ui::TextShaper> shaper;
    bool ready = false;
};

} // namespace

TEST(InspectorCondition_InlineToggleRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorConditionProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    // 인라인 토글 bool은 자기 행이 없고 짝 필드 행이 체크 상자를 가진다(EditorMetadata 3.5절).
    CHECK(source.FindKey(UseLimitRow) == 0);
    CHECK(source.FindKey(UseScaleRow) == 0);
    const uint64 limit = source.FindKey(LimitRow);
    const uint64 scale = source.FindKey(ScaleRow);
    REQUIRE(limit != 0);
    REQUIRE(scale != 0);
    // "useLimit"(거짓)은 꺼짐, "!useScale"(useScale 거짓)은 켜짐이다. 토글 행은 꺼져도 활성이다
    // (격자가 체크 상자 말고 이름·값을 흐린다).
    ui::PropertyGridItem item = Describe(source, limit);
    REQUIRE(item.editConditionToggle.HasValue());
    CHECK(*item.editConditionToggle == ui::CheckState::Unchecked);
    CHECK(item.enabled);
    item = Describe(source, scale);
    REQUIRE(item.editConditionToggle.HasValue());
    CHECK(*item.editConditionToggle == ui::CheckState::Checked);
    // 토글 아닌 EnableIf 행(bool locked는 InlineToggle이 아님)은 체크 상자가 없다.
    CHECK(!Describe(source, source.FindKey(WeightRow)).editConditionToggle.HasValue());

    // 누르면 식이 켜짐이 되는 값을 쓴다 — Transaction 하나, 제목은 UE 글.
    source.OnEditConditionChanged(limit, true);
    CHECK(UseLimit(fixture, probe));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Limit edit condition state"));
    CHECK(*Describe(source, limit).editConditionToggle == ui::CheckState::Checked);
    // 이미 그 값이면 쓰지 않는다.
    source.OnEditConditionChanged(limit, true);
    CHECK(fixture.History().UndoCount() == 1);

    // 뒤집힌 식: 끄면 useScale이 참이 된다.
    source.OnEditConditionChanged(scale, false);
    CHECK(UseScale(fixture, probe));
    CHECK(fixture.History().UndoCount() == 2);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Scale edit condition state"));
    CHECK(*Describe(source, scale).editConditionToggle == ui::CheckState::Unchecked);

    // undo는 bool을 되돌린다.
    editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(!UseScale(fixture, probe));

    // 토글 행이 아닌 행은 Warning만 내고 쓰지 않는다.
    source.OnEditConditionChanged(source.FindKey(WeightRow), true);
    CHECK(fixture.History().UndoCount() == 1);
}

TEST(InspectorCondition_InlineToggleMixedTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorConditionProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorConditionProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    WithCondition(fixture, second,
                  [](InspectorConditionProbeComponent& value) noexcept { value.useLimit = true; });

    InspectorSource source(fixture.allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const uint64 limit = source.FindKey(LimitRow);
    REQUIRE(limit != 0);
    // 대상마다 다르면 섞임이고 편집할 수 있다(35.12절 — 꺼짐 아님).
    const ui::PropertyGridItem item = Describe(source, limit);
    REQUIRE(item.editConditionToggle.HasValue());
    CHECK(*item.editConditionToggle == ui::CheckState::Indeterminate);
    CHECK(item.enabled);
    // 섞임에서 누름은 켜짐이다 — 모든 대상에 한 번에 쓴다.
    source.OnEditConditionChanged(limit, true);
    CHECK(UseLimit(fixture, first));
    CHECK(UseLimit(fixture, second));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(*Describe(source, limit).editConditionToggle == ui::CheckState::Checked);
}

// 토글을 숨긴 경로 행이다. 조건이 거짓이면 행 전체가 꺼지고, 참이면 값만 고칠 수 있다.
TEST(InspectorCondition_HiddenToggle) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorConditionProbeComponent>();
    REQUIRE(!probe.IsNull());
    const editor::InspectorInstanceLayout layouts[] = {
        {.type = GeneratedType<InspectorConditionProbeComponent>::Id(),
         .customize = Delegate<Result<void>(editor::InspectorLayoutBuilder&)>::CreateLambda(
             [](editor::InspectorLayoutBuilder& layout) noexcept {
                 if (auto edited =
                         layout.EditCategory("LOD", editor::InspectorCategoryPriority::Variable,
                                             Text::FromValue("LOD"));
                     !edited) {
                     return edited;
                 }

                 editor::InspectorCustomRow row;
                 row.tag = "Limit";
                 row.field = "limit";
                 row.hidesToggle = true;
                 return layout.AddCustomRow("LOD", Move(row));
             })}};
    InspectorSource source(fixture.allocator);
    source.SetInstanceLayouts(layouts);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const uint64 limit = source.FindKey("InspectorConditionProbeComponent/LOD/Limit");
    REQUIRE(limit != 0);
    ui::PropertyGridItem item = Describe(source, limit);
    CHECK(!item.enabled && !item.editConditionToggle.HasValue());

    WithCondition(fixture, probe,
                  [](InspectorConditionProbeComponent& value) noexcept { value.useLimit = true; });
    source.ReadValues();
    item = Describe(source, limit);
    CHECK(item.enabled && !item.editConditionToggle.HasValue());
}

TEST(InspectorCondition_EnableIfDisablesRowAndChildren) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorConditionProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const uint64 bounds = source.FindKey(BoundsRow);
    const uint64 low = source.FindKey(BoundsLowRow);
    const uint64 weight = source.FindKey(WeightRow);
    REQUIRE(bounds != 0);
    REQUIRE(low != 0);
    REQUIRE(weight != 0);
    CHECK(Describe(source, bounds).enabled);
    CHECK(Describe(source, low).enabled);
    CHECK(Describe(source, weight).enabled);

    // locked가 참이면 "locked == false" 행이 꺼지고 struct 멤버 행도 꺼진다(UE IsParentEnabled).
    REQUIRE(
        source.Handle(source.FindKey(LockedRow)).Set(BoolValue(fixture.allocator, true)).IsOk());
    CHECK(!Describe(source, bounds).enabled);
    CHECK(!Describe(source, low).enabled);
    CHECK(!Describe(source, weight).enabled);
    CHECK(!Describe(source, weight).editConditionToggle.HasValue());
    // 꺼진 행 쓰기는 명령이 거부한다(18.6절 6단계 Disabled).
    auto set = source.Handle(weight).Set(FloatValue(fixture.allocator, 0.75f));
    REQUIRE(set.IsOk());
    CHECK(set.Value().status == CommandStatus::Rejected);
    CHECK(set.Value().issue == CommandIssue::Disabled);

    // 다른 쪽이 되돌려도(undo) 다시 읽기가 켠다.
    editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    source.ReadValues();
    CHECK(Describe(source, low).enabled);
    CHECK(Describe(source, weight).enabled);
}

TEST(InspectorCondition_ShowIfHidesAndRebuilds) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorConditionProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorConditionProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {first};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    // expert가 거짓이면 detail 행이 없다.
    CHECK(source.FindKey(DetailRow) == 0);
    CHECK(!source.StructureChanged());

    // 값이 바뀌면 다시 읽기가 구조 바뀜을 알리고, 다시 지으면 행이 생긴다.
    REQUIRE(
        source.Handle(source.FindKey(ExpertRow)).Set(BoolValue(fixture.allocator, true)).IsOk());
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.FindKey(DetailRow) != 0);
    CHECK(!source.StructureChanged());
    // 되돌리면 다시 사라진다.
    editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    source.ReadValues();
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.FindKey(DetailRow) == 0);

    // 대상마다 다르면(Indeterminate) 보인다(3.4절).
    WithCondition(fixture, second,
                  [](InspectorConditionProbeComponent& value) noexcept { value.expert = true; });
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(source.FindKey(DetailRow) != 0);
}

TEST(InspectorCondition_EditScopeHides) {
    // 판정 함수 하나를 명령과 Inspector가 함께 쓴다(STD115).
    static_assert(editor::AllowsEditScope(EditScope::Any, EditScope::Instance));
    static_assert(editor::AllowsEditScope(EditScope::Instance, EditScope::Instance));
    static_assert(!editor::AllowsEditScope(EditScope::Archetype, EditScope::Instance));
    static_assert(!editor::AllowsEditScope(EditScope::Instance, EditScope::Archetype));

    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorConditionProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    // World 문서 대상은 배치 인스턴스다 — 원형 전용 필드는 숨는다.
    REQUIRE(fixture.document->TargetScope(probe) == EditScope::Instance);
    CHECK(source.FindKey(ArchetypeRow) == 0);
    CHECK(source.FindKey(InstanceRow) != 0);
}

TEST(InspectorCondition_NumericRangeUnitsAndSearchText) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorConditionProbeComponent>();
    REQUIRE(!probe.IsNull());

    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorSource source(fixture.allocator);
    source.SetValueEditors(&editors.registry, InspectorUiContext{.shaper = editors.shaper});
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());

    // 범위: Min 0·Max 1000 밖의 값은 칸이 자른다(쓰기 전 자르기는 명령 몫).
    const uint64 distance = source.FindKey(DistanceRow);
    REQUIRE(distance != 0);
    auto made = source.MakeValueElement(Describe(source, distance), fixture.allocator);
    REQUIRE(made.IsOk());
    auto* entry = ui::ElementCast<ui::NumericEntryBox>(made.Value().Get());
    REQUIRE(entry != nullptr);
    // 단위: 저장 단위 cm, 크기 맞춤 표시(50 cm). 검색 글자는 칸 글자와 같다.
    CHECK(SpinText(*entry).EndsWith(" cm"));
    CHECK(Describe(source, distance).valueText == SpinText(*entry));
    REQUIRE(entry->SetValue(5000.0).IsOk());
    REQUIRE(entry->Value().HasValue());
    CHECK(*entry->Value() == 1000.0);
    REQUIRE(entry->SetValue(-3.0).IsOk());
    CHECK(*entry->Value() == 0.0);

    // 고정 단위(Seconds, FixedUnits)는 그 단위로 보인다.
    const uint64 duration = source.FindKey(DurationRow);
    REQUIRE(duration != 0);
    auto fixed = source.MakeValueElement(Describe(source, duration), fixture.allocator);
    REQUIRE(fixed.IsOk());
    auto* fixedEntry = ui::ElementCast<ui::NumericEntryBox>(fixed.Value().Get());
    REQUIRE(fixedEntry != nullptr);
    CHECK(SpinText(*fixedEntry).EndsWith(" s"));
    CHECK(Describe(source, duration).valueText == SpinText(*fixedEntry));

    // 벡터 struct 필드의 Units는 성분마다 쓴다.
    const uint64 offset = source.FindKey(OffsetRow);
    REQUIRE(offset != 0);
    auto vector = source.MakeValueElement(Describe(source, offset), fixture.allocator);
    REQUIRE(vector.IsOk());
    auto* box = ui::ElementCast<ui::VectorInputBox>(vector.Value().Get());
    REQUIRE(box != nullptr);
    REQUIRE(box->Entry(0) != nullptr);
    CHECK(SpinText(*box->Entry(0)).EndsWith(" cm"));
    // struct 머리는 검색 값 글자가 없다(잎 값만 — UE와 같다).
    CHECK(Describe(source, offset).valueText.IsEmpty());

    // 검색 글자: 정수 10진, bool, 단위 없는 실수.
    CHECK(Describe(source, source.FindKey(LimitRow)).valueText == StringView("10"));
    CHECK(Describe(source, source.FindKey(LockedRow)).valueText == StringView("false"));
    CHECK(Describe(source, source.FindKey(WeightRow)).valueText == StringView("0.5"));
}

TEST(InspectorCondition_ViewStateRemembers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorConditionProbeComponent>();
    REQUIRE(!probe.IsNull());

    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorViewState state(fixture.allocator);
    CHECK(state.SetExpansion({}, true).Error() == ErrorCode::InvalidArgument);
    state.SetViewOptions({.showAllAdvanced = true});
    const ObjectHandle one[] = {probe};

    // 첫 보기에서 struct 행을 펼치면 상태가 기억한다.
    {
        auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                      editors.shaper, ui::Platform{});
        REQUIRE(made.IsOk());
        InspectorView& view = *made.Value();
        REQUIRE(view.Initialize({.editors = &editors.registry, .state = &state}).IsOk());
        REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
        REQUIRE(view.Grid() != nullptr);
        // 보기 설정은 상태의 것으로 시작한다.
        CHECK(view.Grid()->ViewOptions().showAllAdvanced);
        const uint64 bounds = view.FindField(BoundsRow).Key();
        REQUIRE(bounds != 0);
        CHECK(!view.Grid()->IsExpanded(bounds));
        REQUIRE(view.Grid()->SetExpanded(bounds, true).IsOk());
        CHECK(state.Expansion(BoundsRow).ValueOr(false));
    }

    // 같은 상태의 새 보기는 그 펼침으로 시작한다(패널을 닫았다 연 것과 같다).
    auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                  editors.shaper, ui::Platform{});
    REQUIRE(made.IsOk());
    InspectorView& view = *made.Value();
    REQUIRE(view.Initialize({.editors = &editors.registry, .state = &state}).IsOk());
    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
    const uint64 bounds = view.FindField(BoundsRow).Key();
    REQUIRE(bounds != 0);
    CHECK(view.Grid()->IsExpanded(bounds));
    CHECK(view.Grid()->IsItemVisible(view.FindField(BoundsLowRow).Key()));

    // 상태가 없는 보기는 격자 기본(struct 접힘)이다.
    auto plain = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                   editors.shaper, ui::Platform{});
    REQUIRE(plain.IsOk());
    REQUIRE(plain.Value()->Initialize({.editors = &editors.registry}).IsOk());
    REQUIRE(plain.Value()->SetTargets(fixture.Targets(one)).IsOk());
    CHECK(!plain.Value()->Grid()->IsExpanded(plain.Value()->FindField(BoundsRow).Key()));
}

} // namespace inspector_condition_tests_file

#endif
