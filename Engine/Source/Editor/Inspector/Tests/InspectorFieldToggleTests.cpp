#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorEditGate.h>
#include <WorldTestFixtures/CommandFixture.generated.h>

// 필드 행의 잠금과 배치가 여닫는 체크 상자 시험이다(Docs/Design/RocksStrata 29장 ST6d11 — 창
// 없이): 타입의 CanEdit가 거부한 행은 읽기 전용이다, 상자의 세 상태, 잠긴 행에서도 상자와
// 되돌리기가 불린다, 안내는 설정 화면 hook의 안내 뒤다, 마지막 기록이 이긴다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_field_toggle_tests_file {

using editor::InspectorClassLayoutCall;
using editor::InspectorClassLayouts;
using editor::InspectorEditState;
using editor::InspectorFieldToggle;
using editor::InspectorLayoutBuilder;
using editor::InspectorSource;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using world_fixture::CommandProbeComponent;

namespace {

constexpr StringView ToggleOwner = "FieldToggleTests";
constexpr StringView ToggleChildOwner = "FieldToggleTestsLater";

// parent 아래에서 도구 이름이 name인 행의 키다. 없으면 0이다.
uint64 ToggleFindUnder(const InspectorSource& source, uint64 parent, StringView name) noexcept {
    for (uint32 index = 0; index < source.ChildCount(parent); ++index) {
        const uint64 key = source.ChildKey(parent, index);
        if (Describe(source, key).internalName == name) {
            return key;
        }

        if (const uint64 found = ToggleFindUnder(source, key, name)) {
            return found;
        }
    }

    return 0;
}

uint64 ToggleFind(const InspectorSource& source, StringView name) noexcept {
    for (uint32 index = 0; index < source.RootCount(); ++index) {
        if (const uint64 found = ToggleFindUnder(source, source.RootKey(index), name)) {
            return found;
        }
    }

    return 0;
}

void ToggleLock(Fixture& fixture, ObjectHandle probe, bool locked) noexcept {
    CHECK(fixture.world->With<CommandProbeComponent>(
        probe, [&](CommandProbeComponent& value) noexcept { value.locked = locked; }));
}

// 배치가 보는 상자의 상태와 불린 횟수다.
struct ToggleBox {
    ui::CheckState state = ui::CheckState::Unchecked;
    uint32 changes = 0;
    uint32 resets = 0;
    bool lastChange = false;
};

InspectorFieldToggle ToggleMake(ToggleBox& box, bool hasReset) noexcept {
    InspectorFieldToggle toggle;
    toggle.state =
        Delegate<ui::CheckState()>::CreateLambda([&box]() noexcept { return box.state; });
    toggle.change = Delegate<void(bool)>::CreateLambda([&box](bool enabled) noexcept {
        ++box.changes;
        box.lastChange = enabled;
        box.state = ui::ToCheckState(enabled);
    });
    if (hasReset) {
        toggle.reset = Delegate<void()>::CreateLambda([&box]() noexcept {
            ++box.resets;
            box.state = ui::CheckState::Unchecked;
        });
    }

    toggle.toolTip = Text::FromValue("Overrides the parent");
    return toggle;
}

// 툴팁 끝의 안내다. 없으면 빈 글이다.
StringView ToggleNote(const ui::PropertyGridItem& item) noexcept {
    return item.toolTipNote != nullptr ? item.toolTipNote->SourcePattern() : StringView();
}

// intensity 필드에만 안내를 다는 설정 화면 hook이다.
class ToggleGate final : public editor::InspectorEditGate {
public:
    InspectorEditState EditState(ObjectHandle, const PropertyPath& path) noexcept override {
        return !path.steps.IsEmpty() && path.steps[0].fieldId == field
                   ? InspectorEditState{.note = Text::FromValue("From the gate")}
                   : InspectorEditState{};
    }

    Guid field{};
};

} // namespace

// 대상 하나라도 편집을 거부하면 필드 행과 그 자식이 읽기 전용이고 쓰지 않는다. 거부가 풀리면 다시
// 읽을 때 풀린다. hook이 없는 타입의 행은 그대로다.
TEST(InspectorFieldToggle_TypeRefusalLocksRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle open = fixture.MakeProbe<CommandProbeComponent>();
    const ObjectHandle closed = fixture.MakeProbe<CommandProbeComponent>();
    REQUIRE(!open.IsNull() && !closed.IsNull());
    ToggleLock(fixture, closed, true);

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {open};
    REQUIRE(source.SetTargets(fixture.Targets(one)));
    CHECK(!Describe(source, ToggleFind(source, "count")).readOnly);

    const ObjectHandle both[] = {open, closed};
    REQUIRE(source.SetTargets(fixture.Targets(both)));
    const uint64 count = ToggleFind(source, "count");
    const uint64 shown = ToggleFind(source, "shown");
    REQUIRE(count != 0 && shown != 0);
    CHECK(Describe(source, count).readOnly);
    CHECK(Describe(source, shown).readOnly);
    CHECK(!source.Handle(count).IsEditable());
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = 7;
    auto refused = source.Handle(count).Set(value);
    CHECK(!refused && refused.Error() == ErrorCode::PermissionDenied);
    CHECK(fixture.History().UndoCount() == 0u);

    ToggleLock(fixture, closed, false);
    source.ReadValues();
    CHECK(!Describe(source, count).readOnly);
    CHECK(!Describe(source, shown).readOnly);
    CHECK(source.Handle(count).Set(value).IsOk());
    CHECK(fixture.History().UndoCount() == 1u);

    // hook이 없는 타입이다.
    const ObjectHandle plain = fixture.MakeProbe<world_fixture::InspectorProbeComponent>();
    REQUIRE(!plain.IsNull());
    const ObjectHandle plainOne[] = {plain};
    REQUIRE(source.SetTargets(fixture.Targets(plainOne)));
    CHECK(!Describe(source, ToggleFind(source, "speed")).readOnly);
}

// 상자가 꺼지면 행의 값과 자식이 꺼지고, 섞이면 켜진 모양이다. 누름과 되돌리기는 배치로 간다.
// 타입이 거부한 행에서도 그렇다. 되돌리기는 상자가 꺼져 있지 않을 때만 보인다.
TEST(InspectorFieldToggle_BoxOpensTheRow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandProbeComponent>();
    REQUIRE(!probe.IsNull());
    ToggleLock(fixture, probe, true);

    ToggleBox box;
    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(layouts.Register(
        GeneratedType<CommandProbeComponent>::Id(), ToggleOwner,
        InspectorClassLayoutCall::CreateLambda([&box](InspectorLayoutBuilder& layout) noexcept {
            return layout.SetFieldToggle("settings", ToggleMake(box, true));
        })));
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)));
    const uint64 settings = ToggleFind(source, "settings");
    const uint64 shown = ToggleFind(source, "shown");
    REQUIRE(settings != 0 && shown != 0);

    ui::PropertyGridItem item = Describe(source, settings);
    REQUIRE(item.editConditionToggle.HasValue());
    CHECK(*item.editConditionToggle == ui::CheckState::Unchecked);
    REQUIRE(item.editConditionToolTip != nullptr);
    CHECK(item.editConditionToolTip->SourcePattern() == StringView("Overrides the parent"));
    CHECK(item.enabled && item.readOnly && item.editConditionWhenReadOnly);
    CHECK(!item.customResetVisible && !item.differsFromDefault);
    CHECK(!Describe(source, shown).enabled);
    CHECK(!Describe(source, shown).editConditionToggle.HasValue());
    CHECK(!Describe(source, ToggleFind(source, "count")).editConditionToggle.HasValue());

    // 꺼진 상자의 되돌리기는 아무것도 하지 않는다.
    source.OnResetToDefault(settings);
    CHECK(box.resets == 0u);

    source.OnEditConditionChanged(settings, true);
    CHECK(box.changes == 1u && box.lastChange);
    item = Describe(source, settings);
    CHECK(*item.editConditionToggle == ui::CheckState::Checked);
    CHECK(item.customResetVisible);
    CHECK(Describe(source, shown).enabled);

    box.state = ui::CheckState::Indeterminate;
    source.ReadValues();
    item = Describe(source, settings);
    CHECK(*item.editConditionToggle == ui::CheckState::Indeterminate);
    CHECK(item.customResetVisible);
    CHECK(Describe(source, shown).enabled);

    source.OnResetToDefault(settings);
    CHECK(box.resets == 1u);
    CHECK(*Describe(source, settings).editConditionToggle == ui::CheckState::Unchecked);
    CHECK(fixture.History().UndoCount() == 0u);
}

// 필드 자신의 조건이나 읽기 전용은 상자도 끈다. 편집 명령이 없는 보기도 그렇다.
TEST(InspectorFieldToggle_BoxFollowsTheField) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandProbeComponent>();
    REQUIRE(!probe.IsNull());

    ToggleBox box;
    box.state = ui::CheckState::Checked;
    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(layouts.Register(
        GeneratedType<CommandProbeComponent>::Id(), ToggleOwner,
        InspectorClassLayoutCall::CreateLambda([&box](InspectorLayoutBuilder& layout) noexcept {
            const StringView fields[] = {"limit", "shownOnly", "count"};
            for (const StringView field : fields) {
                if (auto set = layout.SetFieldToggle(field, ToggleMake(box, true)); !set) {
                    return set;
                }
            }

            return Result<void>::Success();
        })));
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)));
    const StringView closed[] = {"limit", "shownOnly"};
    for (const StringView field : closed) {
        const uint64 key = ToggleFind(source, field);
        REQUIRE(key != 0);
        CHECK(!Describe(source, key).editConditionWhenReadOnly);
        source.OnEditConditionChanged(key, false);
        source.OnResetToDefault(key);
    }

    CHECK(!Describe(source, ToggleFind(source, "limit")).enabled);
    CHECK(box.changes == 0u && box.resets == 0u);
    CHECK(fixture.world->With<CommandProbeComponent>(
        probe, [](CommandProbeComponent& value) noexcept { value.useLimit = true; }));
    source.ReadValues();
    CHECK(Describe(source, ToggleFind(source, "limit")).enabled);
    CHECK(Describe(source, ToggleFind(source, "limit")).editConditionWhenReadOnly);

    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = one}));
    const uint64 count = ToggleFind(source, "count");
    CHECK(!Describe(source, count).editConditionWhenReadOnly);
    source.OnEditConditionChanged(count, false);
    CHECK(box.changes == 0u);
}

// 안내는 툴팁 끝에 붙고 설정 화면 hook의 안내가 먼저다. 같은 필드의 기록은 마지막 것이 이기고,
// reset이 없는 상자의 행은 보통 되돌리기를 쓴다. 빈 인자는 받지 않는다.
TEST(InspectorFieldToggle_NotesAndRules) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandProbeComponent>();
    REQUIRE(!probe.IsNull());

    ToggleBox first;
    ToggleBox last;
    last.state = ui::CheckState::Checked;
    ErrorCode errors[4] = {};
    InspectorClassLayouts layouts(fixture.allocator);
    const TypeId type = GeneratedType<CommandProbeComponent>::Id();
    REQUIRE(layouts.Register(
        type, ToggleOwner,
        InspectorClassLayoutCall::CreateLambda(
            [&first, &errors](InspectorLayoutBuilder& layout) noexcept {
                errors[0] = layout.SetFieldToggle("", ToggleMake(first, false)).Error();
                errors[1] = layout.SetFieldToggle("count", InspectorFieldToggle{}).Error();
                errors[2] = layout.SetFieldNote("count", Text()).Error();
                errors[3] = layout.SetFieldNote("", Text::FromValue("Note")).Error();
                auto set = layout.SetFieldNote("intensity", Text::FromValue("First note"));
                if (set) {
                    set = layout.SetFieldNote("noSuchField", Text::FromValue("Nowhere"));
                }

                return set ? layout.SetFieldToggle("count", ToggleMake(first, true)) : Move(set);
            })));
    REQUIRE(layouts.Register(
        type, ToggleChildOwner,
        InspectorClassLayoutCall::CreateLambda([&last](InspectorLayoutBuilder& layout) noexcept {
            auto set = layout.SetFieldNote("count", Text::FromValue("Count note"));
            return set ? layout.SetFieldToggle("count", ToggleMake(last, false)) : Move(set);
        })));

    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)));
    for (const ErrorCode error : errors) {
        CHECK(error == ErrorCode::InvalidArgument);
    }

    const uint64 intensity = ToggleFind(source, "intensity");
    const uint64 count = ToggleFind(source, "count");
    REQUIRE(intensity != 0 && count != 0);
    CHECK(ToggleNote(Describe(source, intensity)) == StringView("First note"));
    CHECK(ToggleNote(Describe(source, count)) == StringView("Count note"));
    CHECK(*Describe(source, count).editConditionToggle == ui::CheckState::Checked);

    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = 7;
    REQUIRE(source.Handle(count).Set(value).IsOk());
    CHECK(Describe(source, count).differsFromDefault);
    source.OnResetToDefault(count);
    CHECK(first.resets == 0u && last.resets == 0u);
    CHECK(!Describe(source, count).differsFromDefault);
    CHECK(fixture.History().UndoCount() == 2u);

    ToggleGate gate;
    const FieldSchema* const field = source.Handle(intensity).Field();
    REQUIRE(field != nullptr);
    gate.field = field->id;
    source.SetEditGate(&gate);
    source.ReadValues();
    CHECK(ToggleNote(Describe(source, intensity)) == StringView("From the gate"));
    source.SetEditGate(nullptr);
}

} // namespace inspector_field_toggle_tests_file

#endif
