#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>
#include <Object/InstancedStruct.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <WorldTestFixtures/InspectorPathRowFixture.generated.h>

// 필드의 보통 행을 제자리에서 꾸미는 EditField 시험이다(Docs/Design/RocksStrata 29장 ST6d 세부 16
// ST6d25): 자리와 persistId가 그대로인지, 이름·툴팁·경고·끌기 범위·받는 에셋, enabled, 배열 원소,
// InstancedStruct 안, 경로 행과 함께, 조용한 것과 Warning, 기록 규칙.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_field_edit_tests_file {

using editor::ContainerOp;
using editor::InspectorCustomRow;
using editor::InspectorFieldEdit;
using editor::InspectorInstanceLayout;
using editor::InspectorLayoutBuilder;
using editor::InspectorSource;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorPathEntry;
using world_fixture::InspectorPathProbeComponent;
using world_fixture::InspectorProbeRange;

namespace {

constexpr StringView Root = "InspectorPathProbeComponent/";

// 꾸밀 필드 하나다. warning은 오류 모양이 아닌 경고다.
struct EditSpec {
    StringView path{};
    StringView name{};
    StringView warning{};
    // 배치의 스위치를 따르는 enabled를 주는지다.
    bool switched = false;
    bool hidden = false;
};

// 표대로 꾸미는 배치다. pathRow가 비지 않으면 범주 LOD에 그 필드의 경로 행도 만든다.
struct EditLayout {
    Span<const EditSpec> edits{};
    StringView pathRow{};
    StringView hidden{};
    bool enabled = true;

    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept {
        for (const EditSpec& spec : edits) {
            InspectorFieldEdit edit;
            edit.hidden = spec.hidden;
            if (!spec.name.IsEmpty()) {
                edit.name = Text::FromValue(spec.name);
            }

            if (!spec.warning.IsEmpty()) {
                edit.nameWarning = Text::FromValue(spec.warning);
            }

            if (spec.switched) {
                edit.enabled =
                    Delegate<bool()>::CreateLambda([this]() noexcept { return enabled; });
            }

            if (auto edited = layout.EditField(spec.path, Move(edit)); !edited) {
                return edited;
            }
        }

        if (!hidden.IsEmpty()) {
            if (auto hid = layout.HideField(hidden); !hid) {
                return hid;
            }
        }

        if (pathRow.IsEmpty()) {
            return Result<void>::Success();
        }

        if (auto named = layout.EditCategory("LOD", editor::InspectorCategoryPriority::Variable,
                                             Text::FromValue("LOD"));
            !named) {
            return named;
        }

        InspectorCustomRow row;
        row.tag = "Row";
        row.field = pathRow;
        return layout.AddCustomRow("LOD", Move(row));
    }
};

// Warning 이상 로그를 센다.
class EditWarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        warnings += event.level >= LogLevel::Warning ? 1 : 0;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

// 시험 하나 동안 설치하는 Manual LogSystem이다. 설치 때 나오는 앞 시험의 버림 알림은 세지 않는다.
struct EditWarnings {
    EditWarnings() noexcept : logs(allocator, MakeConfig()), installed(Started(logs, sink)) {
        (void)Take();
    }

    static LogSystem& Started(LogSystem& logs, EditWarningSink& sink) noexcept {
        CHECK(logs.AddSink(sink).IsOk());
        CHECK(logs.Start().IsOk());
        return logs;
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    // 앞서 부른 뒤로 남은 Warning 수다.
    uint32 Take() noexcept {
        logs.Pump();
        const uint32 taken = sink.warnings;
        sink.warnings = 0;
        return taken;
    }

    SystemAllocator allocator;
    EditWarningSink sink;
    LogSystem logs;
    LogInstallScope installed;
};

// 창 없이 원본 하나로 배치 함수를 돌린다.
struct EditBench {
    // 배치 객체는 이 장면보다 오래 산다.
    template <class Layout>
    EditBench(Fixture& fixture, Layout& layout) noexcept
        : instances{{.type = GeneratedType<InspectorPathProbeComponent>::Id(),
                     .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                         &layout, &Layout::Customize)}},
          source(fixture.allocator) {
        source.SetInstanceLayouts(Span<const InspectorInstanceLayout>(instances, 1));
    }

    // "InspectorPathProbeComponent/{rest}" 행의 키다.
    uint64 Key(StringView rest) const noexcept {
        SystemAllocator allocator;
        String id(allocator);
        CHECK(id.TryAssign(Root).IsOk() && id.TryAppend(rest).IsOk());
        return source.FindKey(id.View());
    }

    // 그 행이 보이는 이름 글이 name인지다.
    bool Named(StringView rest, StringView name) const noexcept {
        const uint64 key = Key(rest);
        CHECK(key != 0u);
        return key != 0u &&
               Describe(source, key).displayName.text.SourcePattern() == StringView(name);
    }

    bool Warned(StringView rest, StringView warning) const noexcept {
        const uint64 key = Key(rest);
        CHECK(key != 0u);
        const auto item = Describe(source, key);
        return key != 0u && item.nameWarning.text.SourcePattern() == StringView(warning);
    }

    InspectorInstanceLayout instances[1];
    InspectorSource source;
};

template <class Body>
void WithProbe(Fixture& fixture, ObjectHandle probe, Body&& body) noexcept {
    const auto run = [&](InspectorPathProbeComponent& value) noexcept {
        body(value);
        return Result<void>::Success();
    };
    CHECK(fixture.world->With<InspectorPathProbeComponent>(probe, run).IsOk());
}

void AddEntries(Fixture& fixture, ObjectHandle probe, uint32 count) noexcept {
    WithProbe(fixture, probe, [&](InspectorPathProbeComponent& value) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            CHECK(value.entries.TryPushBack(InspectorPathEntry(fixture.allocator)).IsOk());
        }
    });
}

FieldValue Int32Of(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

} // namespace

// 꾸민 행은 자리·키·persistId가 그대로고 준 것만 달라진다. 이웃 행은 그대로다. 읽기·쓰기·되돌리기는
// 보통 필드 행과 같다.
TEST(InspectorFieldEdit_KeepsThePlace) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    const ObjectHandle targets[] = {probe};
    InspectorSource plain(fixture.allocator);
    REQUIRE(plain.SetTargets(fixture.Targets(targets)).IsOk());

    struct FullLayout {
        Result<void> Customize(InspectorLayoutBuilder& layout) noexcept {
            InspectorFieldEdit edit;
            edit.name = Text::FromValue("Chosen");
            edit.toolTip = Text::FromValue("Pick one.");
            edit.nameNote = Text::FromValue("Note");
            edit.nameWarning = Text::FromValue("Missing");
            edit.nameWarningIsError = true;
            edit.subdued = true;
            edit.slider = editor::InspectorSliderRange{.low = -2.0, .high = 3.0};
            edit.acceptsAsset = Delegate<bool(AssetId)>::CreateLambda(
                [](AssetId asset) noexcept { return asset.IsNull(); });
            return layout.EditField("plain", Move(edit));
        }
    } layout;
    EditBench bench(fixture, layout);
    InspectorSource& source = bench.source;
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 paths = bench.Key("Paths");
    REQUIRE(paths != 0u);
    REQUIRE(source.ChildCount(paths) == plain.ChildCount(plain.FindKey("InspectorPathProbeComponent"
                                                                       "/Paths")));
    for (uint32 index = 0; index < source.ChildCount(paths); ++index) {
        CHECK(source.ChildKey(paths, index) == plain.ChildKey(paths, index));
    }

    const uint64 key = bench.Key("Paths/plain");
    REQUIRE(key != 0u);
    const auto item = Describe(source, key);
    CHECK(item.displayName.text.SourcePattern() == StringView("Chosen"));
    CHECK(item.toolTip.text.SourcePattern() == StringView("Pick one."));
    CHECK(item.nameNote.text.SourcePattern() == StringView("Note"));
    CHECK(item.nameWarning.text.SourcePattern() == StringView("Missing"));
    CHECK(item.nameWarningIsError && item.subduedName);
    // 이름을 바꾼 행은 필드 이름으로도 찾는다.
    CHECK(item.filterText == StringView("Plain"));
    const auto slider = source.Handle(key).RowSliderRange();
    REQUIRE(slider.HasValue());
    CHECK(slider->low == -2.0 && slider->high == 3.0);
    CHECK(source.Handle(key).RowAcceptsAsset(AssetId{}));
    CHECK(!source.Handle(key).RowAcceptsAsset(AssetId{Guid{1, 2}}));

    const auto next = Describe(source, bench.Key("Paths/rare"));
    CHECK(!next.nameWarning.text.IsValid() && !next.subduedName);
    CHECK(!source.Handle(bench.Key("Paths/rare")).RowSliderRange().HasValue());

    REQUIRE(source.Handle(key).Set(Int32Of(fixture.allocator, 9)).IsOk());
    int32 stored = 0;
    WithProbe(fixture, probe,
              [&](InspectorPathProbeComponent& value) noexcept { stored = value.plain; });
    CHECK(stored == 9);
    source.ReadValues();
    CHECK(Describe(source, key).differsFromDefault);
    source.OnResetToDefault(key);
    WithProbe(fixture, probe,
              [&](InspectorPathProbeComponent& value) noexcept { stored = value.plain; });
    CHECK(stored == 5);
}

// struct 멤버, 배열 원소, 원소의 멤버, 올린 struct의 멤버를 꾸민다. 원소가 사라지면 조용히
// 넘어간다.
TEST(InspectorFieldEdit_MembersAndElements) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    AddEntries(fixture, probe, 2);
    const EditSpec edits[] = {{.path = "single.limits.low", .warning = "Low"},
                              {.path = "entries[1]", .name = "Second"},
                              {.path = "entries[1].size", .warning = "Size"},
                              {.path = "entries[7].size", .warning = "Never"}};
    EditLayout layout{.edits = edits};
    EditBench bench(fixture, layout);
    const ObjectHandle targets[] = {probe};
    EditWarnings logs;
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(logs.Take() == 0u);
    CHECK(bench.Warned("Paths/single/limits/low", "Low"));
    CHECK(!bench.Warned("Paths/single/limits/high", "Low"));
    CHECK(bench.Named("Paths/entries/1", "Second"));
    CHECK(!bench.Named("Paths/entries/0", "Second"));
    CHECK(bench.Warned("Paths/entries/1/size", "Size"));
    CHECK(!bench.Warned("Paths/entries/0/size", "Size"));

    const uint64 entries = bench.Key("Paths/entries");
    REQUIRE(bench.source.Handle(bench.source.ChildKey(entries, 1))
                .EditContainer(ContainerOp::Delete)
                .IsOk());
    REQUIRE(bench.source.Rebuild().IsOk());
    CHECK(logs.Take() == 0u);
    CHECK(bench.Key("Paths/entries/1") == 0u);
    CHECK(!bench.Warned("Paths/entries/0/size", "Size"));
}

// enabled가 거짓이면 행과 자식이 꺼지고 쓰기를 거절한다. 부모가 꺼지면 enabled가 참인 자식도
// 꺼진다.
TEST(InspectorFieldEdit_Enabled) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    const EditSpec edits[] = {{.path = "single.limits", .switched = true},
                              {.path = "single.limits.low", .warning = "Low"}};
    EditLayout layout{.edits = edits};
    EditBench bench(fixture, layout);
    InspectorSource& source = bench.source;
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 low = bench.Key("Paths/single/limits/low");
    REQUIRE(low != 0u);
    CHECK(Describe(source, low).enabled && source.CanWrite(low));

    layout.enabled = false;
    source.ReadValues();
    CHECK(!source.StructureChanged());
    CHECK(!Describe(source, bench.Key("Paths/single/limits")).enabled);
    CHECK(!Describe(source, low).enabled && !source.CanWrite(low));
    CHECK(source.Handle(low).Set(Int32Of(fixture.allocator, 5)).Error() ==
          ErrorCode::PermissionDenied);
    CHECK(Describe(source, bench.Key("Paths/single/size")).enabled);

    layout.enabled = true;
    source.ReadValues();
    CHECK(Describe(source, low).enabled && source.CanWrite(low));
}

// 담긴 struct의 멤버를 꾸민다. 비었거나 다른 형이면 알리지 않거나(빔) 없는 이름만 알린다(다른 형).
// 형이 바뀌어 다시 지으면 지금 담긴 struct로 다시 푼다.
TEST(InspectorFieldEdit_InstancedMembers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    const EditSpec edits[] = {{.path = "boxed.size", .warning = "Size"},
                              {.path = "boxed.limits.low", .warning = "Low"}};
    EditLayout layout{.edits = edits};
    EditBench bench(fixture, layout);
    const ObjectHandle targets[] = {probe};
    EditWarnings logs;
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(logs.Take() == 0u);

    WithProbe(fixture, probe, [&](InspectorPathProbeComponent& value) noexcept {
        CHECK(value.boxed.Emplace<InspectorPathEntry>(fixture.types, fixture.allocator).IsOk());
    });
    REQUIRE(bench.source.Rebuild().IsOk());
    CHECK(logs.Take() == 0u);
    CHECK(bench.Warned("Paths/boxed/size", "Size"));
    CHECK(bench.Warned("Paths/boxed/limits/low", "Low"));

    WithProbe(fixture, probe, [&](InspectorPathProbeComponent& value) noexcept {
        CHECK(value.boxed.Emplace<InspectorProbeRange>(fixture.types, fixture.allocator).IsOk());
    });
    REQUIRE(bench.source.Rebuild().IsOk());
    CHECK(logs.Take() == 2u);
    REQUIRE(bench.source.Rebuild().IsOk());
    CHECK(logs.Take() == 0u);
}

// makeAfterValue는 그 필드의 값 칸 뒤에만 붙는다. 빈 결과면 값 칸 그대로이고, 값 칸이 없는 배열
// 머리와 이웃 행에는 붙지 않는다. 칸마다 새로 만들고, 실패는 칸의 실패다.
TEST(InspectorFieldEdit_AfterValue) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());

    struct AfterLayout {
        Result<void> Customize(InspectorLayoutBuilder& layout) noexcept {
            const StringView paths[] = {"plain", "single.limits.low", "entries"};
            for (const StringView path : paths) {
                InspectorFieldEdit edit;
                edit.makeAfterValue =
                    editor::InspectorRowFactory::CreateRaw(this, &AfterLayout::Make);
                if (auto edited = layout.EditField(path, Move(edit)); !edited) {
                    return edited;
                }
            }

            return Result<void>::Success();
        }

        Result<SharedPtr<ui::Element>> Make(Allocator& allocator) noexcept {
            ++calls;
            last.Reset();
            if (error != ErrorCode::None) {
                return Result<SharedPtr<ui::Element>>::Failure(error);
            }

            if (isEmpty) {
                return Result<SharedPtr<ui::Element>>::Success({});
            }

            auto made = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
            if (!made) {
                return Result<SharedPtr<ui::Element>>::Failure(made.Error());
            }

            last = made.Value();
            return Result<SharedPtr<ui::Element>>::Success(made.Value());
        }

        SharedPtr<ui::Element> last;
        uint32 calls = 0;
        bool isEmpty = false;
        ErrorCode error = ErrorCode::None;
    } layout;
    EditBench bench(fixture, layout);
    InspectorSource& source = bench.source;
    editor::InspectorValueEditors editors(fixture.allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors).IsOk());
    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(shaper.IsOk());
    source.SetValueEditors(&editors, editor::InspectorUiContext{.shaper = shaper.Value()});
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 plain = bench.Key("Paths/plain");
    REQUIRE(plain != 0u);
    auto row = source.MakeValueElement(Describe(source, plain), fixture.allocator);
    REQUIRE(row.IsOk() && row.Value());
    CHECK(layout.calls == 1u);
    REQUIRE(ui::ElementCast<ui::HorizontalStack>(row.Value().Get()) != nullptr);
    REQUIRE(row.Value()->ChildCount() == 2u);
    CHECK(ui::ElementCast<ui::NumericEntryBox>(row.Value()->ChildAt(0)) != nullptr);
    CHECK(row.Value()->ChildAt(1) == layout.last.Get());

    auto member = source.MakeValueElement(Describe(source, bench.Key("Paths/single/limits/low")),
                                          fixture.allocator);
    REQUIRE(member.IsOk() && member.Value());
    CHECK(layout.calls == 2u && layout.last && layout.last->Parent() == member.Value().Get());

    REQUIRE(source.MakeValueElement(Describe(source, bench.Key("Paths/rare")), fixture.allocator)
                .IsOk());
    (void)source.MakeValueElement(Describe(source, bench.Key("Paths/entries")), fixture.allocator);
    CHECK(layout.calls == 2u);

    layout.isEmpty = true;
    auto alone = source.MakeValueElement(Describe(source, plain), fixture.allocator);
    REQUIRE(alone.IsOk() && alone.Value());
    CHECK(layout.calls == 3u);
    CHECK(ui::ElementCast<ui::NumericEntryBox>(alone.Value().Get()) != nullptr);

    layout.error = ErrorCode::NotReady;
    CHECK(source.MakeValueElement(Describe(source, plain), fixture.allocator).Error() ==
          ErrorCode::NotReady);
}

// 필드 경로 행의 값 칸 뒤에도 붙고, 같은 필드의 보통 행에는 붙지 않는다. 값을 배치가 대는 행은 받지
// 않는다.
TEST(InspectorFieldEdit_AfterValueOfPathRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());

    struct PathLayout {
        Result<void> Customize(InspectorLayoutBuilder& layout) noexcept {
            InspectorCustomRow row;
            row.tag = "Row";
            row.field = "plain";
            row.makeAfterValue = editor::InspectorRowFactory::CreateRaw(this, &PathLayout::Make);
            if (auto added = layout.AddCustomRow("LOD", Move(row)); !added) {
                return added;
            }

            InspectorCustomRow own;
            own.tag = "Own";
            own.name = Text(Invariant("Own"));
            own.makeValue = editor::InspectorRowFactory::CreateRaw(this, &PathLayout::Make);
            own.makeAfterValue = editor::InspectorRowFactory::CreateRaw(this, &PathLayout::Make);
            CHECK(layout.AddCustomRow("LOD", Move(own)).Error() == ErrorCode::InvalidArgument);
            return Result<void>::Success();
        }

        Result<SharedPtr<ui::Element>> Make(Allocator& allocator) noexcept {
            ++calls;
            auto made = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
            return made ? Result<SharedPtr<ui::Element>>::Success(made.Value())
                        : Result<SharedPtr<ui::Element>>::Failure(made.Error());
        }

        uint32 calls = 0;
    } layout;
    EditBench bench(fixture, layout);
    editor::InspectorValueEditors editors(fixture.allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors).IsOk());
    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(shaper.IsOk());
    bench.source.SetValueEditors(&editors, editor::InspectorUiContext{.shaper = shaper.Value()});
    const ObjectHandle targets[] = {probe};
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());

    auto path = bench.source.MakeValueElement(Describe(bench.source, bench.Key("LOD/Row")),
                                              fixture.allocator);
    REQUIRE(path.IsOk() && path.Value());
    CHECK(layout.calls == 1u && path.Value()->ChildCount() == 2u);
    REQUIRE(
        bench.source
            .MakeValueElement(Describe(bench.source, bench.Key("Paths/plain")), fixture.allocator)
            .IsOk());
    CHECK(layout.calls == 1u);
}

// 같은 필드의 경로 행 자신은 제 기록을 따르고 보통 행만 꾸민다. 경로 행의 자식인 필드는 꾸민다.
// 숨긴 필드는 조용히 넘어간다.
TEST(InspectorFieldEdit_BesidePathRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    const EditSpec edits[] = {{.path = "single.limits", .warning = "Limits"},
                              {.path = "single.limits.low", .warning = "Low"},
                              {.path = "plain", .warning = "Plain"}};
    EditLayout layout{.edits = edits, .pathRow = "single.limits", .hidden = "plain"};
    EditBench bench(fixture, layout);
    const ObjectHandle targets[] = {probe};
    EditWarnings logs;
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(logs.Take() == 0u);
    CHECK(bench.Warned("Paths/single/limits", "Limits"));
    CHECK(!bench.Warned("LOD/Row", "Limits"));
    CHECK(bench.Warned("LOD/Row/low", "Low"));
    CHECK(bench.Key("Paths/plain") == 0u);
}

// hidden이면 그 필드의 행만 없다: struct의 멤버, 원소의 멤버, 담긴 struct의 멤버, 최상위 필드. 같은
// 필드의 경로 행은 그대로 보이고, 경로 행의 자식인 필드는 숨는다.
TEST(InspectorFieldEdit_Hidden) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    AddEntries(fixture, probe, 2);
    WithProbe(fixture, probe, [&](InspectorPathProbeComponent& value) noexcept {
        CHECK(value.boxed.Emplace<InspectorPathEntry>(fixture.types, fixture.allocator).IsOk());
    });
    const EditSpec edits[] = {{.path = "single.limits", .hidden = true},
                              {.path = "single.limits.low", .hidden = true},
                              {.path = "entries[1].size", .hidden = true},
                              {.path = "boxed.size", .hidden = true},
                              {.path = "plain", .warning = "Unused", .hidden = true}};
    EditLayout layout{.edits = edits, .pathRow = "single.limits"};
    EditBench bench(fixture, layout);
    const ObjectHandle targets[] = {probe};
    EditWarnings logs;
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(logs.Take() == 0u);
    CHECK(bench.Key("Paths/single/limits") == 0u);
    CHECK(bench.Key("Paths/single/size") != 0u);
    CHECK(bench.Key("LOD/Row") != 0u);
    CHECK(bench.Key("LOD/Row/low") == 0u);
    CHECK(bench.Key("LOD/Row/high") != 0u);
    CHECK(bench.Key("Paths/entries/1/size") == 0u);
    CHECK(bench.Key("Paths/entries/0/size") != 0u);
    CHECK(bench.Key("Paths/boxed/size") == 0u);
    CHECK(bench.Key("Paths/boxed/limits") != 0u);
    CHECK(bench.Key("Paths/plain") == 0u);
    CHECK(bench.Key("Paths/rare") != 0u);
}

// 없는 이름, 틀린 문법, Map 키를 지나는 경로는 기록마다 한 번 Warning이고 나머지는 그대로 꾸민다.
TEST(InspectorFieldEdit_InvalidPaths) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    const EditSpec edits[] = {{.path = "missing", .warning = "A"},
                              {.path = "entries[", .warning = "B"},
                              {.path = "table[1].low", .warning = "C"},
                              {.path = "plain", .warning = "Good"}};
    EditLayout layout{.edits = edits};
    EditBench bench(fixture, layout);
    const ObjectHandle targets[] = {probe};
    EditWarnings logs;
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(logs.Take() == 3u);
    CHECK(bench.Warned("Paths/plain", "Good"));
    REQUIRE(bench.source.Rebuild().IsOk());
    CHECK(logs.Take() == 0u);
}

// 빈 경로, 같은 경로, 상한을 거절하고 실패하면 준 것이 그대로다. 제자리 기록은 사용자 정의 행의
// 상한에 들지 않는다.
TEST(InspectorFieldEdit_BuilderRules) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto lease = fixture.types.Acquire(GeneratedType<InspectorPathProbeComponent>::Id());
    REQUIRE(lease.IsOk());
    const ObjectAccessContext access = fixture.world->Access();
    InspectorLayoutBuilder layout(fixture.allocator, lease.Value(), {}, fixture.world->Objects(),
                                  access);
    CHECK(layout.EditField("", InspectorFieldEdit{}).Error() == ErrorCode::InvalidArgument);
    InspectorFieldEdit element;
    element.hidden = true;
    CHECK(layout.EditField("entries[0]", Move(element)).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.EditField("plain", InspectorFieldEdit{}).IsOk());
    InspectorFieldEdit again;
    again.name = Text::FromValue("Kept");
    CHECK(layout.EditField("plain", Move(again)).Error() == ErrorCode::AlreadyExists);
    CHECK(again.name.IsValid());
    REQUIRE(layout.Customs().Size() == 1u);
    CHECK(layout.Customs()[0].inPlace && layout.Customs()[0].field.View() == StringView("plain"));

    String path(fixture.allocator);
    for (usize index = 1; index < editor::InspectorMaxFieldEdits; ++index) {
        const char digits[] = {
            static_cast<char>('0' + index / 1000 % 10), static_cast<char>('0' + index / 100 % 10),
            static_cast<char>('0' + index / 10 % 10), static_cast<char>('0' + index % 10)};
        REQUIRE(path.TryAssign("field").IsOk());
        REQUIRE(path.TryAppend(StringView(digits, sizeof(digits))).IsOk());
        REQUIRE(layout.EditField(path.View(), InspectorFieldEdit{}).IsOk());
    }

    CHECK(layout.EditField("rare", InspectorFieldEdit{}).Error() == ErrorCode::CapacityExceeded);
    InspectorCustomRow row;
    row.tag = "Row";
    row.field = "rare";
    CHECK(layout.AddCustomRow("LOD", Move(row)).IsOk());
}

} // namespace inspector_field_edit_tests_file

#endif
