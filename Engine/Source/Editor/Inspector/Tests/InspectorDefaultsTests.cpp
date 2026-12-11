#include "InspectorTestFixture.h"

#include <Core/Text/StringView.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>

// Inspector 기본값·복사 붙여넣기 시험이다(Docs/Design/RocksStrata 29장 ST6c2 세부 8 — 창 없이):
// 노드 기준과 다른 행(값·struct·struct 멤버·배열 머리, 원소 행은 되돌리기 없음), 되돌리기
// Transaction 하나와 제목·undo, 여러 대상 중 다른 대상만 쓰기, 원소 수가 바뀐 되돌리기의 다시 짓기,
// Show Only Modified 보이는 행, 단일 값 복사·붙여넣기(가짜 클립보드 — 정수·실수·enum·공백 다듬기,
// 섞인 값·struct·읽기 전용·클립보드 없음 거짓, 형식 오류는 쓰지 않음).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_defaults_tests_file {

using editor::InspectorSource;
using editor::InspectorValueEditors;
using editor::InspectorView;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorProbeComponent;
using world_fixture::InspectorProbeMode;

namespace {

constexpr StringView SpeedRow = "InspectorProbeComponent/Behavior/speed";
constexpr StringView FixedLimitRow = "InspectorProbeComponent/Behavior/fixedLimit";
constexpr StringView ModeRow = "InspectorProbeComponent/Behavior/mode";
constexpr StringView ValuesRow = "InspectorProbeComponent/Behavior/values";
constexpr StringView RangeRow = "InspectorProbeComponent/Behavior|Limits/range";
constexpr StringView RangeLowRow = "InspectorProbeComponent/Behavior|Limits/range/low";
constexpr StringView RangeHighRow = "InspectorProbeComponent/Behavior|Limits/range/high";
constexpr StringView BrightnessRow = "InspectorProbeComponent/Rendering/brightness";

// 가짜 클립보드다(ui::Platform 함수 포인터는 사용자 자료가 없어 파일 안 저장소를 쓴다).
constexpr usize FakeClipboardBytes = 256;
char clipboardBytes[FakeClipboardBytes]{};
usize clipboardSize = 0;

void SetClipboard(StringView text) noexcept {
    clipboardSize = text.ByteCount() < FakeClipboardBytes ? text.ByteCount() : FakeClipboardBytes;
    for (usize index = 0; index < clipboardSize; ++index) {
        clipboardBytes[index] = text.Data()[index];
    }
}

StringView Clipboard() noexcept {
    return StringView(clipboardBytes, clipboardSize);
}

Result<void> ReadFakeClipboard(String& output) noexcept {
    return output.TryAssign(Clipboard());
}

Result<void> WriteFakeClipboard(StringView text) noexcept {
    if (text.ByteCount() > FakeClipboardBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    SetClipboard(text);
    return Result<void>::Success();
}

constexpr ui::Platform FakePlatform{.readClipboardText = &ReadFakeClipboard,
                                    .writeClipboardText = &WriteFakeClipboard,
                                    .commandIsSuper = false};

int32 Speed(Fixture& fixture, ObjectHandle probe) noexcept {
    int32 speed = -1;
    fixture.WithProbe(probe, [&](InspectorProbeComponent& value) noexcept { speed = value.speed; });
    return speed;
}

bool Differs(InspectorSource& source, StringView row) noexcept {
    return Describe(source, source.FindKey(row)).differsFromDefault;
}

editor::CommandHeader UndoHeader(Fixture& fixture) noexcept {
    return editor::CommandHeader{.document = fixture.document->Id()};
}

} // namespace

TEST(InspectorDefaults_DiffersAndReset) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    // 처음은 모두 기준과 같다.
    CHECK(!Differs(source, SpeedRow));
    CHECK(!Differs(source, RangeRow));
    CHECK(!Differs(source, ValuesRow));

    fixture.WithProbe(probe, [](InspectorProbeComponent& value) noexcept { value.speed = 7; });
    source.ReadValues();
    CHECK(Differs(source, SpeedRow));
    CHECK(!Differs(source, BrightnessRow));

    // 되돌리기는 Transaction 하나("Reset to Default")이고 undo가 앞 값으로 돌린다.
    source.OnResetToDefault(source.FindKey(SpeedRow));
    CHECK(Speed(fixture, probe) == 3);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Reset to Default"));
    CHECK(!Differs(source, SpeedRow));
    // 같은 행은 쓰지 않는다.
    source.OnResetToDefault(source.FindKey(SpeedRow));
    CHECK(fixture.History().UndoCount() == 1);
    REQUIRE(fixture.commands.Undo(UndoHeader(fixture)).IsSuccess());
    CHECK(Speed(fixture, probe) == 7);

    // 배열 머리는 다름·되돌리기가 있고 원소 행은 없다(저장 차이 단위 — 세부 4). 되돌리면 원소 수가
    // 바뀌어 바로 다시 짓는다.
    fixture.WithProbe(probe, [](InspectorProbeComponent& value) noexcept {
        (void)value.values.TryPushBack(5);
        (void)value.values.TryPushBack(6);
    });
    REQUIRE(source.Rebuild().IsOk());
    const uint64 values = source.FindKey(ValuesRow);
    REQUIRE(values != 0);
    CHECK(Describe(source, values).differsFromDefault);
    REQUIRE(source.ChildCount(values) == 2u);
    CHECK(!Describe(source, source.ChildKey(values, 0)).differsFromDefault);
    source.OnResetToDefault(values);
    usize count = 99;
    fixture.WithProbe(
        probe, [&](InspectorProbeComponent& value) noexcept { count = value.values.Size(); });
    CHECK(count == 0u);
    CHECK(source.ChildCount(source.FindKey(ValuesRow)) == 0u);
    CHECK(!Differs(source, ValuesRow));
    CHECK(fixture.History().NextUndoTitle() == StringView("Reset to Default"));
}

TEST(InspectorDefaults_StructAndTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    fixture.WithProbe(first, [](InspectorProbeComponent& value) noexcept { value.range.low = 4; });
    fixture.WithProbe(second, [](InspectorProbeComponent& value) noexcept { value.speed = 9; });

    InspectorSource source(fixture.allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    // 대상 하나라도 다르면 다르다. struct 행은 아래 멤버가 바뀌면 다르고, 멤버 행은 자기만 본다.
    CHECK(Differs(source, SpeedRow));
    CHECK(Differs(source, RangeRow));
    CHECK(Differs(source, RangeLowRow));
    CHECK(!Differs(source, RangeHighRow));

    // 여러 대상 되돌리기는 다른 대상만 쓴다(Transaction 하나).
    source.OnResetToDefault(source.FindKey(SpeedRow));
    CHECK(Speed(fixture, first) == 3);
    CHECK(Speed(fixture, second) == 3);
    CHECK(fixture.History().UndoCount() == 1);

    // struct 행 되돌리기는 struct 전체다.
    source.OnResetToDefault(source.FindKey(RangeRow));
    int32 low = -1;
    fixture.WithProbe(first,
                      [&](InspectorProbeComponent& value) noexcept { low = value.range.low; });
    CHECK(low == 0);
    CHECK(!Differs(source, RangeRow));
    CHECK(!Differs(source, RangeLowRow));
    CHECK(fixture.History().UndoCount() == 2);
}

TEST(InspectorDefaults_ShowOnlyModified) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    fixture.WithProbe(probe, [](InspectorProbeComponent& value) noexcept { value.speed = 7; });

    InspectorValueEditors editors(fixture.allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors).IsOk());
    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(shaper.IsOk());
    auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                  shaper.Value(), FakePlatform);
    REQUIRE(made.IsOk());
    InspectorView& view = *made.Value();
    REQUIRE(view.Initialize({.editors = &editors}).IsOk());
    const ObjectHandle one[] = {probe};
    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
    ui::PropertyGrid& grid = *view.Grid();
    const uint64 speed = view.FindField(SpeedRow).Key();
    const uint64 brightness = view.FindField(BrightnessRow).Key();
    CHECK(grid.IsItemVisible(speed));
    CHECK(grid.IsItemVisible(brightness));

    // 바뀐 행만 보인다(격자가 differsFromDefault로 거른다 — 세부 6).
    REQUIRE(grid.SetViewOptions({.showOnlyModified = true}).IsOk());
    CHECK(grid.IsItemVisible(speed));
    CHECK(!grid.IsItemVisible(brightness));
    REQUIRE(grid.SetViewOptions({.showOnlyModified = false}).IsOk());
    CHECK(grid.IsItemVisible(brightness));
}

TEST(InspectorDefaults_CopyPaste) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle other = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull() && !other.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const uint64 speed = source.FindKey(SpeedRow);
    REQUIRE(speed != 0);
    // 클립보드가 없으면 끈다.
    CHECK(!source.CanCopy(speed));
    CHECK(!source.CanPaste(speed));
    source.SetPlatform(FakePlatform);
    CHECK(source.CanCopy(speed));
    CHECK(source.CanPaste(speed));
    // struct 행은 단일 값이 아니고, 읽기 전용 행은 붙여넣지 않는다.
    CHECK(!source.CanCopy(source.FindKey(RangeRow)));
    CHECK(source.CanCopy(source.FindKey(FixedLimitRow)));
    CHECK(!source.CanPaste(source.FindKey(FixedLimitRow)));

    SetClipboard("");
    source.OnCopy(speed);
    CHECK(Clipboard() == "3");
    // 앞뒤 공백을 떼고 행 형식으로 읽어 Transaction 하나("Paste Property")로 쓴다.
    SetClipboard(" 42\n");
    source.OnPaste(speed);
    CHECK(Speed(fixture, probe) == 42);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Paste Property"));
    // 형식이 맞지 않으면 쓰지 않는다(Warning).
    SetClipboard("fast");
    source.OnPaste(speed);
    CHECK(Speed(fixture, probe) == 42);
    CHECK(fixture.History().UndoCount() == 1);

    // 실수·enum 왕복이다.
    const uint64 brightness = source.FindKey(BrightnessRow);
    SetClipboard("2.5");
    source.OnPaste(brightness);
    float bright = 0.0f;
    fixture.WithProbe(probe,
                      [&](InspectorProbeComponent& value) noexcept { bright = value.brightness; });
    CHECK(bright == 2.5f);
    source.OnCopy(brightness);
    CHECK(Clipboard() == "2.5");
    const uint64 mode = source.FindKey(ModeRow);
    fixture.WithProbe(probe, [](InspectorProbeComponent& value) noexcept {
        value.mode = InspectorProbeMode::Run;
    });
    source.ReadValues();
    source.OnCopy(mode);
    CHECK(Clipboard() == "Run");
    fixture.WithProbe(probe, [](InspectorProbeComponent& value) noexcept {
        value.mode = InspectorProbeMode::Idle;
    });
    source.ReadValues();
    source.OnPaste(mode);
    InspectorProbeMode pasted = InspectorProbeMode::Idle;
    fixture.WithProbe(probe, [&](InspectorProbeComponent& value) noexcept { pasted = value.mode; });
    CHECK(pasted == InspectorProbeMode::Run);

    // 섞인 값은 복사하지 않는다(붙여넣기는 모든 대상에 쓴다).
    fixture.WithProbe(other, [](InspectorProbeComponent& value) noexcept { value.speed = 5; });
    const ObjectHandle both[] = {probe, other};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const uint64 mixed = source.FindKey(SpeedRow);
    CHECK(!source.CanCopy(mixed));
    SetClipboard("8");
    source.OnPaste(mixed);
    CHECK(Speed(fixture, probe) == 8);
    CHECK(Speed(fixture, other) == 8);
    CHECK(source.CanCopy(mixed));
}

} // namespace inspector_defaults_tests_file

#endif
