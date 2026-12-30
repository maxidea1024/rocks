#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorValueEditors.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <WorldTestFixtures/InspectorOptionsFixture.generated.h>
#include <WorldTestFixtures/InspectorOptionsFixture.h>

// Inspector 후보 콤보 시험이다(Docs/Design/Localization 8.4절 "LZ5e 구현 규칙" LZ5e3 —
// EditorMetadata 2.5절 Options, UE GetOptions): 후보 함수가 있는 String·Name 행(배열 원소 포함)은
// 검색 콤보이고 고르면 값을 쓴다(코드 고름은 쓰지 않는다). 후보는 부를 때마다 다시 읽는다. 지금
// 값이 후보 밖이면 맨 앞에 더하고 빈 값은 고름 없음이다. 여러 대상은 교집합이고 값이 다르면 고름
// 없음이다. 읽기 전용 행은 꺼진 콤보다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_options_tests_file {

using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using world_fixture::InspectorOptionsProbeComponent;

namespace {

constexpr StringView QualityRow = "InspectorOptionsProbeComponent/Options/quality";
constexpr StringView ChannelRow = "InspectorOptionsProbeComponent/Options/channel";
constexpr StringView TagsRow = "InspectorOptionsProbeComponent/Options/tags";
constexpr StringView FirstTagRow = "InspectorOptionsProbeComponent/Options/tags/0";
constexpr StringView ShownOnlyRow = "InspectorOptionsProbeComponent/Options/shownOnly";
constexpr StringView PlainRow = "InspectorOptionsProbeComponent/Options/plain";

// 값 칸을 만드는 등록부와 시험 셰이퍼다.
struct CellSetup {
    CellSetup(Fixture& fixture, InspectorSource& source) noexcept : editors(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(editors).IsOk();
        if (made) {
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = made.Value()});
        }
    }

    InspectorValueEditors editors;
    bool ready = false;
};

// row 값 칸을 holder에 쥐고 후보 콤보를 돌려준다(콤보가 아니면 null).
ui::SearchableComboBox* MakeCombo(Fixture& fixture, InspectorSource& source, StringView row,
                                  SharedPtr<ui::Element>& holder) noexcept {
    auto element =
        source.MakeValueElement(Describe(source, source.FindKey(row)), fixture.allocator);
    CHECK(element.IsOk());
    holder = element ? element.Value() : SharedPtr<ui::Element>{};
    auto* combo = ui::ElementCast<ui::SearchableComboBox>(holder.Get());
    return combo != nullptr && combo->Combo() != nullptr ? combo : nullptr;
}

// 콤보 항목이 expected와 같은지다.
bool HasOptions(const ui::SearchableComboBox& combo, Span<const StringView> expected) noexcept {
    if (combo.OptionCount() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (combo.OptionAt(index) != expected[index]) {
            return false;
        }
    }

    return true;
}

template <class Body>
void WithOptions(Fixture& fixture, ObjectHandle probe, Body&& body) noexcept {
    (void)fixture.world->With<InspectorOptionsProbeComponent>(
        probe, [&](InspectorOptionsProbeComponent& value) noexcept {
            body(value);
            return Result<void>::Success();
        });
}

String ReadText(InspectorSource& source, StringView row, Allocator& allocator) noexcept {
    FieldValue value(allocator);
    String text(allocator);
    const auto handle = source.Handle(source.FindKey(row));
    if (handle.Read(value)) {
        CHECK((value.kind == ValueKind::Name ? handle.NameText(value.name, text)
                                             : text.TryAssign(value.string.View()))
                  .IsOk());
    }

    return text;
}

} // namespace

TEST(InspectorOptions_ComboRowsWriteChoices) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);

    // 멤버 함수 후보: 빈 값은 더하지 않고 고름 없음이다.
    SharedPtr<ui::Element> cell;
    ui::SearchableComboBox* quality = MakeCombo(fixture, source, QualityRow, cell);
    REQUIRE(quality != nullptr);
    const StringView lowHigh[] = {"Low", "High"};
    CHECK(HasOptions(*quality, Span<const StringView>(lowHigh)));
    CHECK(quality->Combo()->SelectedIndex() == -1);

    // 코드 고름은 쓰지 않고 사용자 고름은 쓴다.
    const usize before = fixture.History().UndoCount();
    REQUIRE(quality->Combo()->Select(0, ui::SelectionCause::Direct).IsOk());
    CHECK(fixture.History().UndoCount() == before);
    CHECK(ReadText(source, QualityRow, fixture.allocator).IsEmpty());
    REQUIRE(quality->Combo()->Select(1, ui::SelectionCause::Pointer).IsOk());
    CHECK(fixture.History().UndoCount() == before + 1);
    CHECK(ReadText(source, QualityRow, fixture.allocator).View() == StringView("High"));

    // 후보는 부를 때마다 다시 읽는다(멤버 함수가 대상 값을 본다).
    WithOptions(fixture, probe,
                [](InspectorOptionsProbeComponent& value) noexcept { value.extended = true; });
    Array<String> options(fixture.allocator);
    REQUIRE(source.Handle(source.FindKey(QualityRow)).ValueOptions(options).IsOk());
    REQUIRE(options.Size() == 3u);
    CHECK(options[2].View() == StringView("Ultra"));

    // 지금 값이 후보 밖이면 맨 앞에 더해 고른다(값을 조용히 바꾸지 않는다).
    WithOptions(fixture, probe, [](InspectorOptionsProbeComponent& value) noexcept {
        CHECK(value.quality.TryAssign(StringView("Custom")).IsOk());
    });
    quality = MakeCombo(fixture, source, QualityRow, cell);
    REQUIRE(quality != nullptr);
    const StringView withCustom[] = {"Custom", "Low", "High", "Ultra"};
    CHECK(HasOptions(*quality, Span<const StringView>(withCustom)));
    CHECK(quality->Combo()->SelectedIndex() == 0);

    // static 후보의 Name 행은 Name으로 쓴다.
    ui::SearchableComboBox* channel = MakeCombo(fixture, source, ChannelRow, cell);
    REQUIRE(channel != nullptr);
    const StringView channels[] = {"Music", "Voice"};
    // None은 빈 값이라 "None" 항목을 더하지 않고 고름 없음이다.
    CHECK(HasOptions(*channel, Span<const StringView>(channels)));
    CHECK(channel->Combo()->SelectedIndex() == -1);
    REQUIRE(channel->Combo()->Select(1, ui::SelectionCause::Pointer).IsOk());
    CHECK(ReadText(source, ChannelRow, fixture.allocator).View() == StringView("Voice"));

    // 배열 원소 행도 후보 콤보다.
    REQUIRE(source.Handle(source.FindKey(TagsRow)).EditContainer(editor::ContainerOp::Add).IsOk());
    REQUIRE(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    ui::SearchableComboBox* tag = MakeCombo(fixture, source, FirstTagRow, cell);
    REQUIRE(tag != nullptr);
    CHECK(tag->IsEnabled());
    CHECK(HasOptions(*tag, Span<const StringView>(channels)));
    REQUIRE(tag->Combo()->Select(0, ui::SelectionCause::Pointer).IsOk());
    CHECK(ReadText(source, FirstTagRow, fixture.allocator).View() == StringView("Music"));

    // 읽기 전용 행은 꺼진 콤보고(후보는 그대로 — extended라 Ultra까지), 후보 함수가 없는 행은
    // ValueOptions가 Unsupported다.
    ui::SearchableComboBox* shownOnly = MakeCombo(fixture, source, ShownOnlyRow, cell);
    REQUIRE(shownOnly != nullptr);
    CHECK(!shownOnly->IsEnabled());
    const StringView extendedOptions[] = {"Low", "High", "Ultra"};
    CHECK(HasOptions(*shownOnly, Span<const StringView>(extendedOptions)));
    CHECK(source.Handle(source.FindKey(PlainRow)).ValueOptions(options).Error() ==
          ErrorCode::Unsupported);
    CHECK(options.IsEmpty());
    CHECK(MakeCombo(fixture, source, PlainRow, cell) == nullptr);
    CHECK(source.Handle(source.FindKey(TagsRow)).ValueOptions(options).Error() ==
          ErrorCode::Unsupported);
}

TEST(InspectorOptions_MixedTargetsIntersect) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    WithOptions(fixture, first, [](InspectorOptionsProbeComponent& value) noexcept {
        CHECK(value.quality.TryAssign(StringView("Low")).IsOk());
    });
    WithOptions(fixture, second, [](InspectorOptionsProbeComponent& value) noexcept {
        value.extended = true;
        CHECK(value.quality.TryAssign(StringView("High")).IsOk());
    });

    InspectorSource source(fixture.allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);

    // 후보는 첫 대상 순서의 교집합이다(둘째의 Ultra는 빠진다). 값이 다르면 고름 없음이다.
    SharedPtr<ui::Element> cell;
    ui::SearchableComboBox* quality = MakeCombo(fixture, source, QualityRow, cell);
    REQUIRE(quality != nullptr);
    const StringView lowHigh[] = {"Low", "High"};
    CHECK(HasOptions(*quality, Span<const StringView>(lowHigh)));
    CHECK(quality->Combo()->SelectedIndex() == -1);

    // 고르면 모든 대상에 한 번에 쓴다.
    REQUIRE(quality->Combo()->Select(0, ui::SelectionCause::Pointer).IsOk());
    String firstValue(fixture.allocator);
    String secondValue(fixture.allocator);
    WithOptions(fixture, first, [&](InspectorOptionsProbeComponent& value) noexcept {
        CHECK(firstValue.TryAssign(value.quality.View()).IsOk());
    });
    WithOptions(fixture, second, [&](InspectorOptionsProbeComponent& value) noexcept {
        CHECK(secondValue.TryAssign(value.quality.View()).IsOk());
    });
    CHECK(firstValue.View() == StringView("Low"));
    CHECK(secondValue.View() == StringView("Low"));
}

} // namespace inspector_options_tests_file

#endif
