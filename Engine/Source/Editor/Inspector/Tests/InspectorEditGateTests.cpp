#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorEditGate.h>

// Inspector 행 편집 상태 hook 시험이다(Docs/Design/RocksStrata 31장 세부 14 c1 — 창 없이): hook이
// 막은 행은 읽기 전용(쓰기 PermissionDenied)이고 툴팁 안내를 싣는다, 막지 않은 행은 그대로다,
// 안내만 있는 행은 쓸 수 있다, hook 상태는 값을 다시 읽을 때마다 다시 정한다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_edit_gate_tests_file {

using editor::InspectorEditState;
using editor::InspectorSource;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr StringView GateSpeedRow = "InspectorProbeComponent/Behavior/speed";
constexpr StringView GateBrightnessRow = "InspectorProbeComponent/Rendering/brightness";
constexpr StringView GateRangeLowRow = "InspectorProbeComponent/Behavior|Limits/range/low";

// 시험 hook이다: speed 필드는 lockSpeed면 막고 안내 "Locked by test", range 필드(안쪽 행 포함)는
// 안내 "Shadowed by test"만 단다. 부른 수를 센다.
class FakeGate final : public editor::InspectorEditGate {
public:
    InspectorEditState EditState(ObjectHandle, const PropertyPath& path) noexcept override {
        ++calls;
        if (path.steps.IsEmpty()) {
            return {};
        }

        if (lockSpeed && speed != nullptr && path.steps[0].fieldId == speed->id) {
            return {.readOnly = true, .note = Text::FromValue("Locked by test")};
        }

        if (range != nullptr && path.steps[0].fieldId == range->id) {
            return {.note = Text::FromValue("Shadowed by test")};
        }

        return {};
    }

    const FieldSchema* speed = nullptr;
    const FieldSchema* range = nullptr;
    bool lockSpeed = true;
    uint32 calls = 0;
};

FieldValue GateInt32Value(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

bool GateHasNote(const ui::PropertyGridItem& item) noexcept {
    return item.toolTipNote != nullptr && !item.toolTipNote->IsEmpty();
}

} // namespace

TEST(InspectorEditGate_LocksRowAndAddsNote) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    FakeGate gate;
    InspectorSource source(fixture.allocator);
    source.SetEditGate(&gate);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const uint64 speed = source.FindKey(GateSpeedRow);
    gate.speed = source.Handle(speed).Field();
    REQUIRE(gate.speed != nullptr);
    gate.range =
        source.Handle(source.FindKey("InspectorProbeComponent/Behavior|Limits/range")).Field();
    REQUIRE(gate.range != nullptr);
    source.ReadValues();
    CHECK(gate.calls > 0u);

    // 막은 행: 읽기 전용, 안내, 쓰기 PermissionDenied(명령을 부르지 않는다).
    const ui::PropertyGridItem locked = Describe(source, speed);
    CHECK(locked.readOnly);
    CHECK(GateHasNote(locked));
    CHECK(!source.Handle(speed).IsEditable());
    auto written = source.Handle(speed).Set(GateInt32Value(fixture.allocator, 5));
    REQUIRE(!written);
    CHECK(written.Error() == ErrorCode::PermissionDenied);
    CHECK(fixture.History().UndoCount() == 0u);

    // 막지 않은 행은 그대로다.
    const uint64 brightness = source.FindKey(GateBrightnessRow);
    const ui::PropertyGridItem open = Describe(source, brightness);
    CHECK(!open.readOnly);
    CHECK(!GateHasNote(open));
    CHECK(source.Handle(brightness).IsEditable());

    // 안내만 있는 안쪽 행은 쓸 수 있다.
    const uint64 low = source.FindKey(GateRangeLowRow);
    const ui::PropertyGridItem shadowed = Describe(source, low);
    CHECK(!shadowed.readOnly);
    CHECK(GateHasNote(shadowed));
    CHECK(source.Handle(low).IsEditable());

    // 다시 읽으면 hook 상태를 다시 정한다.
    gate.lockSpeed = false;
    source.ReadValues();
    const ui::PropertyGridItem unlocked = Describe(source, speed);
    CHECK(!unlocked.readOnly);
    CHECK(!GateHasNote(unlocked));
    auto rewritten = source.Handle(speed).Set(GateInt32Value(fixture.allocator, 5));
    REQUIRE(rewritten);
    CHECK(fixture.History().UndoCount() == 1u);
}

// hook이 없으면 안내가 없고 필드 메타만 본다.
TEST(InspectorEditGate_AbsentKeepsDefaults) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    source.ReadValues();
    const ui::PropertyGridItem item = Describe(source, source.FindKey(GateSpeedRow));
    CHECK(!item.readOnly);
    CHECK(!GateHasNote(item));
}

} // namespace inspector_edit_gate_tests_file

#endif
