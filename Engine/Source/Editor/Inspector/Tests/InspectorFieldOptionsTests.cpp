#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorFieldOptions.h>
#include <Inspector/InspectorValueEditors.h>
#include <Object/InstancedStruct.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <WorldTestFixtures/InspectorOptionsFixture.generated.h>
#include <WorldTestFixtures/InspectorPathRowFixture.generated.h>

// 배치가 주는 후보 목록 시험이다(Docs/Design/RocksStrata 29장 ST6d15): struct 멤버의 행이 콤보가
// 되고, 배열 원소와 InstancedStruct 안은 그대로다. 필드의 후보 함수보다 먼저고 필드 공장보다는
// 뒤다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_field_options_tests_file {

using editor::InspectorClassLayoutCall;
using editor::InspectorClassLayouts;
using editor::InspectorEmptyOption;
using editor::InspectorFieldOptions;
using editor::InspectorLayoutBuilder;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueArgs;
using editor::InspectorValueCell;
using editor::InspectorValueEditors;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorOptionsProbeComponent;
using world_fixture::InspectorPathEntry;
using world_fixture::InspectorPathProbeComponent;

namespace {

constexpr StringView OptionsOwner = "FieldOptionsTests";
constexpr StringView SingleRow = "InspectorPathProbeComponent/Paths/single/label";
constexpr StringView ElementRow = "InspectorPathProbeComponent/Paths/entries/0/label";
constexpr StringView BoxedRow = "InspectorPathProbeComponent/Paths/boxed/label";
constexpr StringView OptionsRow = "InspectorOptionsProbeComponent/Options/";

// 배치가 내는 후보다. 시험이 바꾼다.
struct OptionsList {
    Array<StringView> names;
    ErrorCode error = ErrorCode::None;
    uint32 calls = 0;

    explicit OptionsList(Allocator& allocator) noexcept : names(allocator) {
    }

    Result<void> Write(Array<String>& out) noexcept {
        ++calls;
        for (const StringView name : names) {
            String option(names.GetAllocator());
            if (!option.TryAssign(name) || !out.TryPushBack(Move(option))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
    }

    bool Has(StringView value) const noexcept {
        for (const StringView name : names) {
            if (name == value) {
                return true;
            }
        }

        return false;
    }
};

InspectorFieldOptions OptionsOf(OptionsList& list, bool isLabeled = false) noexcept {
    InspectorFieldOptions options;
    options.list = Delegate<Result<void>(Array<String>&)>::CreateLambda(
        [&list](Array<String>& out) noexcept { return list.Write(out); });
    if (isLabeled) {
        options.label = editor::InspectorOptionLabeler::CreateLambda(
            [&list](StringView value, String& out) noexcept {
                auto written = out.TryAssign(value);
                return written && !list.Has(value) ? out.TryAppend(" (missing)") : Move(written);
            });
    }

    return options;
}

// layout 하나를 Probe 형에 등록하고 그 객체를 보인다.
template <class Probe>
struct OptionsScene {
    template <class Layout>
    explicit OptionsScene(Layout&& layout) noexcept
        : editors(fixture.allocator), layouts(fixture.allocator), source(fixture.allocator) {
        if (!fixture.Start()) {
            return;
        }

        probe = fixture.MakeProbe<Probe>();
        auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = !probe.IsNull() && shaper && editor::RegisterDefaultValueEditors(editors) &&
                layouts.Register(GeneratedType<Probe>::Id(), OptionsOwner,
                                 InspectorClassLayoutCall::CreateLambda(layout));
        if (ready) {
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = shaper.Value()});
            source.SetClassLayouts(&layouts);
        }
    }

    bool Show() noexcept {
        const ObjectHandle one[] = {probe};
        return source.SetTargets(fixture.Targets(one)).IsOk();
    }

    // row의 칸을 만들어 쥔다. 콤보가 아니면 null이다.
    ui::SearchableComboBox* Combo(StringView row) noexcept {
        const uint64 key = source.FindKey(row);
        CHECK(key != 0);
        auto element = source.MakeValueElement(Describe(source, key), fixture.allocator);
        CHECK(element);
        cell = element ? element.Value() : SharedPtr<ui::Element>{};
        return ui::ElementCast<ui::SearchableComboBox>(cell.Get());
    }

    String Read(StringView row) noexcept {
        FieldValue value(fixture.allocator);
        String text(fixture.allocator);
        CHECK(source.Handle(source.FindKey(row)).Read(value));
        CHECK(text.TryAssign(value.string.View()));
        return text;
    }

    template <class Body>
    void With(Body&& body) noexcept {
        CHECK(fixture.world->template With<Probe>(probe, [&](Probe& value) noexcept {
            body(value);
            return Result<void>::Success();
        }));
    }

    Fixture fixture;
    InspectorValueEditors editors;
    InspectorClassLayouts layouts;
    InspectorSource source;
    ObjectHandle probe;
    SharedPtr<ui::Element> cell;
    bool ready = false;
};

template <usize Count>
bool HasOptions(const ui::SearchableComboBox& combo, const StringView (&expected)[Count]) noexcept {
    if (combo.OptionCount() != Count) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        if (combo.OptionAt(index) != expected[index]) {
            return false;
        }
    }

    return true;
}

Result<InspectorValueCell> MakeOwnOptionsCell(const InspectorValueArgs& args) noexcept {
    return editor::MakeLabeledOptionsCell(args,
                                          {.item = editor::InspectorOptionLabeler::CreateLambda(
                                               [](StringView value, String& out) noexcept {
                                                   auto written = out.TryAssign("Own ");
                                                   return written ? out.TryAppend(value)
                                                                  : Move(written);
                                               })},
                                          InspectorEmptyOption::Hidden);
}

} // namespace

// struct 멤버의 행만 콤보다. 같은 struct의 다른 멤버, 배열 원소, InstancedStruct 안의 같은 이름은
// 그대로다. 고르면 한 번에 되돌린다.
TEST(InspectorFieldOptions_StructMember) {
    SystemAllocator allocator;
    OptionsList list(allocator);
    REQUIRE(list.names.TryAppend(Span<const StringView>({"East", "West"})));
    OptionsScene<InspectorPathProbeComponent> scene(
        [&list](InspectorLayoutBuilder& layout) noexcept {
            for (const StringView path :
                 {StringView("entries.label"), StringView("boxed.label"), StringView("single.none"),
                  StringView("single"), StringView("single.label.x"), StringView("single.size")}) {
                if (auto set = layout.SetFieldOptions(path, OptionsOf(list)); !set) {
                    return set;
                }
            }

            return layout.SetFieldOptions("single.label", OptionsOf(list));
        });
    REQUIRE(scene.ready);
    scene.With([&](InspectorPathProbeComponent& value) noexcept {
        InspectorPathEntry entry(scene.fixture.allocator);
        CHECK(value.entries.TryPushBack(Move(entry)));
        CHECK(
            value.boxed.Emplace<InspectorPathEntry>(scene.fixture.types, scene.fixture.allocator));
    });
    REQUIRE(scene.Show());

    CHECK(scene.Combo(ElementRow) == nullptr);
    CHECK(scene.Combo(BoxedRow) == nullptr);
    CHECK(scene.Combo("InspectorPathProbeComponent/Paths/single/size") == nullptr);
    CHECK(list.calls == 0);
    ui::SearchableComboBox* const combo = scene.Combo(SingleRow);
    REQUIRE(combo != nullptr && combo->Combo() != nullptr);
    CHECK(list.calls == 1);
    CHECK(HasOptions(*combo, {"East", "West"}) && combo->Combo()->SelectedIndex() == -1);

    const usize before = scene.fixture.History().UndoCount();
    REQUIRE(combo->Combo()->Select(1, ui::SelectionCause::Pointer));
    CHECK(scene.Read(SingleRow).View() == "West");
    CHECK(scene.fixture.History().UndoCount() == before + 1);

    // 부를 때마다 다시 읽는다.
    list.names.Clear();
    REQUIRE(list.names.TryPushBack("North"));
    Array<String> options(allocator);
    REQUIRE(scene.source.Handle(scene.source.FindKey(SingleRow)).ValueOptions(options));
    CHECK(options.Size() == 1 && options[0].View() == "North");

    // 실패하면 그 오류고 비어 있다. 칸은 지금 값만 낸다.
    list.error = ErrorCode::NotReady;
    CHECK(scene.source.Handle(scene.source.FindKey(SingleRow)).ValueOptions(options).Error() ==
          ErrorCode::NotReady);
    CHECK(options.IsEmpty());
    ui::SearchableComboBox* const failed = scene.Combo(SingleRow);
    REQUIRE(failed != nullptr);
    CHECK(HasOptions(*failed, {"West"}) && failed->Combo()->SelectedIndex() == 0);
}

// label은 후보 밖의 지금 값에 까닭을 붙이고, Offered는 빈 값 항목을 더한다. 마지막 기록이 이긴다.
TEST(InspectorFieldOptions_LabelsAndEmpty) {
    SystemAllocator allocator;
    OptionsList first(allocator);
    OptionsList list(allocator);
    REQUIRE(list.names.TryPushBack("East"));
    OptionsScene<InspectorPathProbeComponent> scene(
        [&first, &list](InspectorLayoutBuilder& layout) noexcept {
            auto set = layout.SetFieldOptions("single.label", OptionsOf(first));
            return set ? layout.SetFieldOptions("single.label", OptionsOf(list, true)) : Move(set);
        });
    REQUIRE(scene.ready);
    scene.With([](InspectorPathProbeComponent& value) noexcept {
        CHECK(value.single.label.TryAssign("Gone"));
    });
    REQUIRE(scene.Show());
    ui::SearchableComboBox* const labeled = scene.Combo(SingleRow);
    REQUIRE(labeled != nullptr);
    CHECK(HasOptions(*labeled, {"Gone (missing)", "East"}));
    CHECK(labeled->Combo()->SelectedIndex() == 0 && first.calls == 0);
    REQUIRE(labeled->Combo()->Select(1, ui::SelectionCause::Pointer));
    CHECK(scene.Read(SingleRow).View() == "East");

    OptionsScene<InspectorPathProbeComponent> offered(
        [&list](InspectorLayoutBuilder& layout) noexcept {
            InspectorFieldOptions options = OptionsOf(list);
            options.empty = InspectorEmptyOption::Offered;
            return layout.SetFieldOptions("single.label", Move(options));
        });
    REQUIRE(offered.ready && offered.Show());
    ui::SearchableComboBox* const combo = offered.Combo(SingleRow);
    REQUIRE(combo != nullptr);
    CHECK(HasOptions(*combo, {"None", "East"}) && combo->Combo()->SelectedIndex() == 0);
}

// 필드의 후보 함수보다 먼저고, 필드 공장이 있으면 공장이 이긴다. 읽기 전용 행은 꺼진 콤보다. 빈
// 인자는 오류다.
TEST(InspectorFieldOptions_OrderAndRules) {
    SystemAllocator allocator;
    OptionsList list(allocator);
    REQUIRE(list.names.TryPushBack("Mine"));
    ErrorCode errors[2] = {};
    OptionsScene<InspectorOptionsProbeComponent> scene(
        [&list, &errors](InspectorLayoutBuilder& layout) noexcept {
            errors[0] = layout.SetFieldOptions("", OptionsOf(list)).Error();
            errors[1] = layout.SetFieldOptions("plain", InspectorFieldOptions{}).Error();
            for (const StringView path : {StringView("quality"), StringView("channel"),
                                          StringView("shownOnly"), StringView("extended")}) {
                if (auto set = layout.SetFieldOptions(path, OptionsOf(list)); !set) {
                    return set;
                }
            }

            return Result<void>::Success();
        });
    REQUIRE(scene.ready && scene.Show());
    CHECK(errors[0] == ErrorCode::InvalidArgument && errors[1] == ErrorCode::InvalidArgument);

    const auto row = [&](StringView field) noexcept {
        String text(scene.fixture.allocator);
        CHECK((text.TryAssign(OptionsRow) && text.TryAppend(field)));
        return text;
    };
    for (const StringView field :
         {StringView("quality"), StringView("channel"), StringView("shownOnly")}) {
        ui::SearchableComboBox* const combo = scene.Combo(row(field).View());
        REQUIRE(combo != nullptr);
        CHECK(HasOptions(*combo, {"Mine"}) && combo->IsEnabled() == (field != "shownOnly"));
    }

    CHECK(scene.Combo(row("plain").View()) == nullptr);
    CHECK(scene.Combo(row("extended").View()) == nullptr);

    const FieldSchema* const quality =
        scene.source.Handle(scene.source.FindKey(row("quality").View())).Field();
    REQUIRE(quality != nullptr);
    REQUIRE(scene.editors.RegisterField(quality->id, OptionsOwner, &MakeOwnOptionsCell));
    ui::SearchableComboBox* const own = scene.Combo(row("quality").View());
    REQUIRE(own != nullptr);
    CHECK(HasOptions(*own, {"Own Mine"}));
    CHECK(scene.editors.UnregisterOwner(OptionsOwner) == 1u);
}

} // namespace inspector_field_options_tests_file

#endif
