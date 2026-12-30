#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorStructRows.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Inspector/InspectorViewState.h>
#include <Object/InstancedStruct.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <WorldTestFixtures/InspectorPathRowFixture.generated.h>

// Inspector 필드 경로 행·고급 펼침 시험이다(Docs/Design/RocksStrata 29장 ST6d 세부 9 ST6d7): 배열
// 원소 멤버·struct 경로 행의 읽기·쓰기·되돌리기·복사·실행 취소, 묶음 안 순서와 이름·검색 글, 숨긴
// 필드, 묶음 안 묶음과 자식 행 이름과 끌기 범위(ST6d12), enabled와 EnableIf·ShowIf, 키와 persistId,
// 대상마다 다른 원소 수, 원소 수가 바뀔 때, 오류와 Warning, InstancedStruct 안(ST6d9),
// SetShowAdvanced, struct 필드 펼치기(ST6d10).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_path_row_tests_file {

using editor::ContainerOp;
using editor::InspectorCustomGroup;
using editor::InspectorCustomRow;
using editor::InspectorInstanceLayout;
using editor::InspectorLayoutBuilder;
using editor::InspectorRowFactory;
using editor::InspectorRowMenuItem;
using editor::InspectorSource;
using editor::InspectorValueEditors;
using editor::InspectorView;
using editor::InspectorViewState;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorPathEntry;
using world_fixture::InspectorPathProbeComponent;
using world_fixture::InspectorProbeRange;

namespace {

constexpr StringView Root = "InspectorPathProbeComponent/";
constexpr StringView EntriesRow = "InspectorPathProbeComponent/Paths/entries";
constexpr Vec2 PathTestView{420, 900};
// 배치 하나가 만드는 행 수 상한이다.
constexpr usize MaxSpecs = 16;

// 배치가 만들 경로 행 하나다(name이 비면 필드 표시 이름).
struct RowSpec {
    StringView tag{};
    StringView field{};
    StringView name{};
    StringView filter{};
    bool advanced = false;
    // 값 칸을 배치가 만든다.
    bool hasOwnCell = false;
    Span<const ObjectHandle> objects{};
    uint32* doubleClicks = nullptr;
};

// 표대로 행을 만드는 배치다: rows는 범주 LOD의 맨 위 행, children은 그 범주 묶음 Group의 자식이다.
struct PathLayout {
    Span<const RowSpec> rows{};
    Span<const RowSpec> children{};
    StringView hidden{};
    bool enabled = true;
    bool shown = true;
    Optional<bool> pathsAdvanced{};
    bool expandGroup = false;
    // 비지 않으면 묶음의 지금 이름이다.
    StringView currentName{};
    uint32 customizes = 0;
    uint32 cellsMade = 0;
    const ui::Element* lastCell = nullptr;

    bool Enabled() noexcept {
        return enabled;
    }

    bool Shown() noexcept {
        return shown;
    }

    // 배치가 만드는 값 칸이다.
    Result<SharedPtr<ui::Element>> MakeCell(Allocator& allocator) noexcept {
        using Made = Result<SharedPtr<ui::Element>>;
        ++cellsMade;
        auto made = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!made) {
            return Made::Failure(made.Error());
        }

        lastCell = made.Value().Get();
        return Made::Success(made.Value());
    }

    InspectorCustomRow Make(const RowSpec& spec) noexcept {
        InspectorCustomRow row;
        row.tag = spec.tag;
        row.field = spec.field;
        row.advanced = spec.advanced;
        row.objects = spec.objects;
        if (uint32* const clicks = spec.doubleClicks; clicks != nullptr) {
            row.onDoubleClicked =
                Delegate<void()>::CreateLambda([clicks]() noexcept { ++*clicks; });
        }

        row.enabled = Delegate<bool()>::CreateRaw(this, &PathLayout::Enabled);
        row.visible = Delegate<bool()>::CreateRaw(this, &PathLayout::Shown);
        if (!spec.name.IsEmpty()) {
            row.name = Text::FromValue(spec.name);
        }

        if (!spec.filter.IsEmpty()) {
            row.filterText = Text::FromValue(spec.filter);
        }

        if (spec.hasOwnCell) {
            row.makeValue = InspectorRowFactory::CreateRaw(this, &PathLayout::MakeCell);
        }

        return row;
    }

    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept {
        ++customizes;
        if (auto edited = layout.EditCategory("LOD", editor::InspectorCategoryPriority::Variable,
                                              Text::FromValue("LOD"));
            !edited) {
            return edited;
        }

        if (pathsAdvanced) {
            // 마지막 기록이 이긴다.
            auto set = layout.SetShowAdvanced("Paths", !pathsAdvanced.Value());
            if (set) {
                set = layout.SetShowAdvanced("Paths", pathsAdvanced.Value());
            }

            if (!set) {
                return set;
            }
        }

        if (!hidden.IsEmpty()) {
            if (auto hid = layout.HideField(hidden); !hid) {
                return hid;
            }
        }

        for (const RowSpec& spec : rows) {
            if (auto added = layout.AddCustomRow("LOD", Make(spec)); !added) {
                return added;
            }
        }

        if (children.IsEmpty()) {
            return Result<void>::Success();
        }

        InspectorCustomRow made[MaxSpecs];
        for (usize index = 0; index < children.Size(); ++index) {
            made[index] = Make(children[index]);
        }

        InspectorCustomGroup group;
        group.tag = "Group";
        group.name = Text::FromValue("Group");
        group.rows = Span<InspectorCustomRow>(made, children.Size());
        group.expandOnBuild = expandGroup;
        if (!currentName.IsEmpty()) {
            group.currentName = Delegate<Text()>::CreateLambda([this]() noexcept {
                return currentName.IsEmpty() ? Text() : Text::FromValue(currentName);
            });
        }

        return layout.AddCustomGroup("LOD", Move(group));
    }

    InspectorInstanceLayout Instance() noexcept {
        return {.type = GeneratedType<InspectorPathProbeComponent>::Id(),
                .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                    this, &PathLayout::Customize)};
    }
};

// Warning 이상 로그를 센다.
class WarningSink final : public RuntimeLogSink {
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
struct WarningCapture {
    WarningCapture() noexcept : logs(allocator, MakeConfig()), installed(Started(logs, sink)) {
        (void)Take();
    }

    static LogSystem& Started(LogSystem& logs, WarningSink& sink) noexcept {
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
    WarningSink sink;
    LogSystem logs;
    LogInstallScope installed;
};

template <class Body>
void WithPaths(Fixture& fixture, ObjectHandle probe, Body&& body) noexcept {
    const auto run = [&](InspectorPathProbeComponent& value) noexcept {
        body(value);
        return Result<void>::Success();
    };
    CHECK(fixture.world->With<InspectorPathProbeComponent>(probe, run).IsOk());
}

// 원소 count개를 넣는다(size는 10·20·…, label은 비어 있음).
void AddEntries(Fixture& fixture, ObjectHandle probe, uint32 count) noexcept {
    WithPaths(fixture, probe, [&](InspectorPathProbeComponent& value) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            InspectorPathEntry entry(fixture.allocator);
            entry.size = 10.0f * static_cast<float>(index + 1);
            CHECK(value.entries.TryPushBack(Move(entry)).IsOk());
        }
    });
}

float EntrySize(Fixture& fixture, ObjectHandle probe, usize index) noexcept {
    float size = -1;
    WithPaths(fixture, probe, [&](InspectorPathProbeComponent& value) noexcept {
        size = index < value.entries.Size() ? value.entries[index].size : -1;
    });
    return size;
}

FieldValue FloatValue(Allocator& allocator, float number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Float32;
    value.float32 = number;
    return value;
}

FieldValue Int32Value(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

// "InspectorPathProbeComponent/{rest}" 행의 키다.
uint64 RowKey(const InspectorSource& source, StringView rest) noexcept {
    SystemAllocator allocator;
    String id(allocator);
    CHECK(id.TryAssign(Root).IsOk() && id.TryAppend(rest).IsOk());
    return source.FindKey(id.View());
}

// 원본 하나와 배치 하나다(창 없이).
struct SourceSetup {
    SourceSetup(Fixture& fixture, PathLayout& layout) noexcept
        : instances{layout.Instance()}, source(fixture.allocator) {
        source.SetInstanceLayouts(Span<const InspectorInstanceLayout>(instances, 1));
    }

    InspectorInstanceLayout instances[1];
    InspectorSource source;
};

editor::CommandHeader UndoHeader(Fixture& fixture) noexcept {
    return {.requestId = 1,
            .document = fixture.document->Id(),
            .expectedRevision = editor::AnyRevision,
            .transactionId = 0,
            .origin = editor::CommandOrigin::User};
}

// 다른 원본(다른 창)에서 entries의 index번째 원소를 지운다.
void DeleteElsewhere(Fixture& fixture, ObjectHandle probe, uint32 index) noexcept {
    InspectorSource other(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(other.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 entries = other.FindKey(EntriesRow);
    REQUIRE(entries != 0u);
    REQUIRE(other.Handle(other.ChildKey(entries, index)).EditContainer(ContainerOp::Delete).IsOk());
}

// root 아래에서 글자가 text인 첫 글자 상자다.
ui::EditableTextBox* FindTextBox(ui::Element& root, StringView text) noexcept {
    if (auto* box = ui::ElementCast<ui::EditableTextBox>(&root);
        box != nullptr && box->Editor().GetText() == text) {
        return box;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (ui::EditableTextBox* found = FindTextBox(*root.ChildAt(index), text)) {
            return found;
        }
    }

    return nullptr;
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

// boxed와 boxedShown에 원소 하나짜리 steps가 있는 InspectorPathEntry를 담는다.
void FillBoxes(Fixture& fixture, ObjectHandle probe) noexcept {
    WithPaths(fixture, probe, [&](InspectorPathProbeComponent& value) noexcept {
        for (InstancedStruct<>* box : {&value.boxed, &value.boxedShown}) {
            REQUIRE(box->Emplace<InspectorPathEntry>(fixture.types, fixture.allocator).IsOk());
            CHECK(box->Get<InspectorPathEntry>()->steps.TryPushBack(InspectorProbeRange{}).IsOk());
        }
    });
}

// boxed에 InspectorProbeRange를 담는다(다른 형).
void FillOtherBox(Fixture& fixture, ObjectHandle probe) noexcept {
    WithPaths(fixture, probe, [&](InspectorPathProbeComponent& value) noexcept {
        CHECK(value.boxed.Emplace<InspectorProbeRange>(fixture.types, fixture.allocator).IsOk());
    });
}

} // namespace

// 배열 원소 멤버·struct 멤버 경로 행은 보통 필드 행처럼 읽고 쓰고 되돌린다. Transaction 제목은 필드
// 이름이고 자식 행이 이어진다. 기본 행과 키·persistId가 다르다.
TEST(InspectorPathRow_ReadWriteResetAndUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    AddEntries(fixture, probe, 2);
    const RowSpec rows[] = {{.tag = "Size", .field = "entries[1].size", .name = "Screen Size"},
                            {.tag = "Limits", .field = "single.limits"},
                            {.tag = "Low", .field = "single.limits.low"},
                            {.tag = "Left", .field = "pair.left"},
                            {.tag = "Pair", .field = "pair"},
                            {.tag = "Tint", .field = "tint"},
                            {.tag = "Measured", .field = "entries[0].measured"},
                            {.tag = "Steps", .field = "entries[0].steps"}};
    PathLayout layout{.rows = rows};
    SourceSetup setup(fixture, layout);
    InspectorSource& source = setup.source;
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 size = RowKey(source, "LOD/Size");
    REQUIRE(size != 0u);
    ui::PropertyGridItem item = Describe(source, size);
    CHECK(item.kind == ui::PropertyGridItemKind::Property);
    CHECK(item.displayName.text.SourcePattern() == StringView("Screen Size"));
    CHECK(item.internalName == StringView("size"));
    CHECK(item.enabled && !item.readOnly && !item.advanced);
    CHECK(source.CanWrite(size));
    FieldValue read(fixture.allocator);
    REQUIRE(source.ReadField(size, read).IsOk());
    CHECK(read.float32 == 20.0f);
    REQUIRE(source.Handle(size).Set(FloatValue(fixture.allocator, 0.5f)).IsOk());
    CHECK(EntrySize(fixture, probe, 1) == 0.5f);
    CHECK(EntrySize(fixture, probe, 0) == 10.0f);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Size"));
    REQUIRE(fixture.commands.Undo(UndoHeader(fixture)).IsSuccess());
    source.ReadValues();
    CHECK(!source.StructureChanged());
    REQUIRE(source.ReadField(size, read).IsOk());
    CHECK(read.float32 == 20.0f);

    // 기본 행이 그대로 있고 키가 다르다. 다시 지어도 경로 행 키는 같다.
    const uint64 plainSize = RowKey(source, "Paths/entries/1/size");
    REQUIRE(plainSize != 0u);
    CHECK(plainSize != size);
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Size") == size);

    // struct 행의 자식은 행의 persistId를 잇고, 되돌리기는 필드 행과 같다.
    const uint64 childLow = RowKey(source, "LOD/Limits/low");
    const uint64 low = RowKey(source, "LOD/Low");
    REQUIRE(childLow != 0u);
    REQUIRE(low != 0u);
    CHECK(childLow != low);
    CHECK(Describe(source, RowKey(source, "LOD/Limits")).displayName.text.SourcePattern() ==
          StringView("Limits"));
    REQUIRE(source.Handle(childLow).Set(Int32Value(fixture.allocator, 9)).IsOk());
    CHECK(Describe(source, low).differsFromDefault);
    source.OnResetToDefault(low);
    CHECK(!Describe(source, low).differsFromDefault);
    REQUIRE(source.ReadField(childLow, read).IsOk());
    CHECK(read.signedInteger == 0);

    // Atomic struct의 멤버는 되돌리기 단위가 아니다(그 struct 행만 되돌린다).
    REQUIRE(source.Handle(RowKey(source, "LOD/Left")).Set(Int32Value(fixture.allocator, 7)).IsOk());
    CHECK(!Describe(source, RowKey(source, "LOD/Left")).differsFromDefault);
    CHECK(!Describe(source, RowKey(source, "LOD/Pair/left")).differsFromDefault);
    CHECK(Describe(source, RowKey(source, "LOD/Pair")).differsFromDefault);

    // FlattenStruct 필드도 이름 있는 행 하나다.
    CHECK(source.ChildCount(RowKey(source, "LOD/Tint")) == 2u);
    CHECK(RowKey(source, "LOD/Tint/red") != 0u);
    // DisplayOnly는 읽기 전용이다.
    CHECK(Describe(source, RowKey(source, "LOD/Measured")).readOnly);

    // 배열로 끝나는 경로 행은 머리다. 원소를 더하고 다시 지으면 원소 행이 생긴다.
    const uint64 steps = RowKey(source, "LOD/Steps");
    REQUIRE(steps != 0u);
    CHECK(Describe(source, steps).kind == ui::PropertyGridItemKind::ArrayHeader);
    REQUIRE(source.Handle(steps).EditContainer(ContainerOp::Add).IsOk());
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Steps") == steps);
    CHECK(RowKey(source, "LOD/Steps/0/low") != 0u);
}

// 묶음 자식은 기록 순서다. 이름을 바꾼 행은 필드 이름으로도 찾고 filterText를 주면 그 글이다. 숨긴
// 필드도 경로 행으로는 보인다. advanced는 배치가 정한다.
TEST(InspectorPathRow_GroupNamesAndHiddenField) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    AddEntries(fixture, probe, 1);
    const RowSpec rows[] = {{.tag = "Rare", .field = "rare"},
                            {.tag = "More", .field = "plain", .advanced = true}};
    const RowSpec children[] = {
        {.tag = "Second", .field = "entries[0].count", .name = "Triangles"},
        {.tag = "First", .field = "plain", .name = "Kept", .filter = "Search Me"},
        {.tag = "Third", .field = "single.size"}};
    PathLayout layout{.rows = rows, .children = children, .hidden = "plain"};
    SourceSetup setup(fixture, layout);
    InspectorSource& source = setup.source;
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    CHECK(RowKey(source, "Paths/plain") == 0u);
    const uint64 group = RowKey(source, "LOD/Group");
    REQUIRE(group != 0u);
    REQUIRE(source.ChildCount(group) == 3u);
    CHECK(source.ChildKey(group, 0) == RowKey(source, "LOD/Group/Second"));
    CHECK(source.ChildKey(group, 1) == RowKey(source, "LOD/Group/First"));
    CHECK(source.ChildKey(group, 2) == RowKey(source, "LOD/Group/Third"));
    CHECK(Describe(source, source.ChildKey(group, 0)).filterText == StringView("Count"));
    CHECK(Describe(source, source.ChildKey(group, 1)).filterText == StringView("Search Me"));
    CHECK(Describe(source, source.ChildKey(group, 2)).filterText.IsEmpty());
    // 필드의 Advanced는 보지 않는다.
    CHECK(!Describe(source, RowKey(source, "LOD/Rare")).advanced);
    CHECK(Describe(source, RowKey(source, "LOD/More")).advanced);

    // 보임이 거짓이면 행이 없다(다시 읽기가 구조 바뀜을 본다).
    layout.shown = false;
    source.ReadValues();
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Rare") == 0u);
}

// 묶음 안 묶음은 바깥 묶음의 행 뒤에 온다. 자식 행 이름은 준 것까지만 바뀐다. 끌기 범위는 준 행만
// 있다. 바깥 묶음을 숨기면 안쪽도 없다(ST6d12).
TEST(InspectorPathRow_NestedGroupsAndCells) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    AddEntries(fixture, probe, 1);
    struct NestedLayout {
        Result<void> Customize(InspectorLayoutBuilder& layout) noexcept {
            InspectorCustomRow sizes[1];
            sizes[0].tag = "Size";
            sizes[0].field = "single.size";
            sizes[0].slider = editor::InspectorSliderRange{.low = -2.0, .high = 3.0};
            InspectorCustomGroup outer;
            outer.tag = "Outer";
            outer.name = Text::FromValue("Outer");
            outer.rows = sizes;
            missingParent = Add(layout, "Early", "Outer", {});
            if (auto added = layout.AddCustomGroup("LOD", Move(outer)); !added) {
                return added;
            }

            InspectorCustomRow limits[1];
            Text names[] = {Text::FromValue("Lowest")};
            limits[0].tag = "Limits";
            limits[0].field = "single.limits";
            limits[0].childNames = names;
            CHECK(Add(layout, "Inner", "Outer", limits) == ErrorCode::None);
            CHECK(Add(layout, "Deep", "Inner", {}) == ErrorCode::None);
            repeatedGroup = Add(layout, "Inner", "Deep", {});
            repeatedRow = Add(layout, "Size", "Outer", {});
            return Result<void>::Success();
        }

        static ErrorCode Add(InspectorLayoutBuilder& layout, StringView tag, StringView parent,
                             Span<InspectorCustomRow> rows) noexcept {
            InspectorCustomGroup group;
            group.tag = tag;
            group.parent = parent;
            group.name = Text::FromValue(tag);
            group.rows = rows;
            auto added = layout.AddCustomGroup("LOD", Move(group));
            return added ? ErrorCode::None : added.Error();
        }

        ErrorCode missingParent = ErrorCode::None;
        ErrorCode repeatedGroup = ErrorCode::None;
        ErrorCode repeatedRow = ErrorCode::None;
    } layout;
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorPathProbeComponent>::Id(),
         .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
             &layout, &NestedLayout::Customize)}};
    InspectorSource source(fixture.allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(layout.missingParent == ErrorCode::NotFound);
    CHECK(layout.repeatedGroup == ErrorCode::AlreadyExists);
    CHECK(layout.repeatedRow == ErrorCode::AlreadyExists);

    const uint64 outer = RowKey(source, "LOD/Outer");
    const uint64 inner = RowKey(source, "LOD/Outer/Inner");
    const uint64 size = RowKey(source, "LOD/Outer/Size");
    REQUIRE(outer != 0u && inner != 0u && size != 0u);
    REQUIRE(source.ChildCount(outer) == 2u);
    CHECK(source.ChildKey(outer, 0) == size);
    CHECK(source.ChildKey(outer, 1) == inner);
    const uint64 limits = RowKey(source, "LOD/Inner/Limits");
    REQUIRE(limits != 0u);
    REQUIRE(source.ChildCount(inner) == 2u);
    CHECK(source.ChildKey(inner, 0) == limits);
    CHECK(source.ChildKey(inner, 1) == RowKey(source, "LOD/Inner/Deep"));

    // low, step, high, ratio다(노출되지 않은 internal은 없다).
    REQUIRE(source.ChildCount(limits) == 4u);
    CHECK(Describe(source, source.ChildKey(limits, 0)).displayName.text.SourcePattern() ==
          StringView("Lowest"));
    CHECK(Describe(source, source.ChildKey(limits, 1)).displayName.text.SourcePattern() !=
          StringView("Lowest"));

    const auto slider = source.Handle(size).RowSliderRange();
    REQUIRE(slider.HasValue());
    CHECK(slider->low == -2.0 && slider->high == 3.0);
    CHECK(!source.Handle(limits).RowSliderRange().HasValue());
}

// enabled가 거짓이면 행과 자식이 꺼지고 쓰기·되돌리기를 거절한다. EnableIf와 함께(AND) 보고,
// ShowIf가 거짓이면 조용히 숨는다.
TEST(InspectorPathRow_EnabledAndConditions) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    AddEntries(fixture, probe, 1);
    const RowSpec rows[] = {{.tag = "Active", .field = "entries[0].active"},
                            {.tag = "Count", .field = "entries[0].count"},
                            {.tag = "Detail", .field = "entries[0].detail"},
                            {.tag = "Limits", .field = "single.limits"}};
    PathLayout layout{.rows = rows};
    SourceSetup setup(fixture, layout);
    InspectorSource& source = setup.source;
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 active = RowKey(source, "LOD/Active");
    const uint64 count = RowKey(source, "LOD/Count");
    const uint64 low = RowKey(source, "LOD/Limits/low");
    REQUIRE(active != 0u);
    REQUIRE(count != 0u);
    REQUIRE(low != 0u);
    CHECK(RowKey(source, "LOD/Detail") != 0u);
    CHECK(Describe(source, count).enabled);
    REQUIRE(source.Handle(low).Set(Int32Value(fixture.allocator, 3)).IsOk());

    layout.enabled = false;
    source.ReadValues();
    CHECK(!source.StructureChanged());
    CHECK(!Describe(source, count).enabled);
    CHECK(!Describe(source, RowKey(source, "LOD/Limits")).enabled);
    CHECK(!Describe(source, low).enabled);
    CHECK(!source.CanWrite(low));
    CHECK(source.Handle(low).Set(Int32Value(fixture.allocator, 5)).Error() ==
          ErrorCode::PermissionDenied);
    {
        WarningCapture logs;
        source.OnResetToDefault(low);
        CHECK(logs.Take() == 1u);
    }

    FieldValue read(fixture.allocator);
    REQUIRE(source.ReadField(low, read).IsOk());
    CHECK(read.signedInteger == 3);
    // 같은 필드의 기본 행은 배치의 enabled를 보지 않는다.
    CHECK(Describe(source, RowKey(source, "Paths/single/limits/low")).enabled);

    layout.enabled = true;
    source.ReadValues();
    CHECK(Describe(source, low).enabled);
    FieldValue off(fixture.allocator);
    off.kind = ValueKind::Bool;
    off.boolean = false;
    REQUIRE(source.Handle(active).Set(off).IsOk());
    CHECK(Describe(source, active).enabled);
    CHECK(!Describe(source, count).enabled);
    CHECK(source.StructureChanged());
    WarningCapture logs;
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Detail") == 0u);
    CHECK(RowKey(source, "LOD/Count") == count);
    CHECK(logs.Take() == 0u);
}

// 값 칸만 배치가 만든 행은 이름, 편집 조건, 되돌리기, 쓰기가 필드 행 그대로다. 자식 행은 보통
// 칸이다.
TEST(InspectorPathRow_OwnValueCell) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    AddEntries(fixture, probe, 1);
    const RowSpec rows[] = {{.tag = "Active", .field = "entries[0].active"},
                            {.tag = "Count", .field = "entries[0].count", .hasOwnCell = true},
                            {.tag = "Limits", .field = "single.limits", .hasOwnCell = true},
                            {.tag = "Plain", .field = "plain", .hasOwnCell = true}};
    PathLayout layout{.rows = rows};
    SourceSetup setup(fixture, layout);
    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorSource& source = setup.source;
    source.SetValueEditors(&editors.registry, editor::InspectorUiContext{.shaper = editors.shaper});
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 count = RowKey(source, "LOD/Count");
    const uint64 limits = RowKey(source, "LOD/Limits");
    const uint64 low = RowKey(source, "LOD/Limits/low");
    REQUIRE(count != 0u && limits != 0u && low != 0u);

    const ui::PropertyGridItem item = Describe(source, count);
    CHECK(item.displayName.text.SourcePattern() == StringView("Count"));
    auto cell = source.MakeValueElement(item, fixture.allocator);
    REQUIRE(cell.IsOk());
    CHECK(cell.Value().Get() == layout.lastCell && layout.cellsMade == 1u);
    auto parent = source.MakeValueElement(Describe(source, limits), fixture.allocator);
    REQUIRE(parent.IsOk());
    CHECK(parent.Value().Get() == layout.lastCell && layout.cellsMade == 2u);
    auto child = source.MakeValueElement(Describe(source, low), fixture.allocator);
    REQUIRE(child.IsOk());
    CHECK(layout.cellsMade == 2u);

    REQUIRE(source.Handle(count).Set(Int32Value(fixture.allocator, 7)).IsOk());
    FieldValue read(fixture.allocator);
    REQUIRE(source.ReadField(count, read).IsOk());
    CHECK(read.signedInteger == 7);
    const uint64 plain = RowKey(source, "LOD/Plain");
    REQUIRE(source.Handle(plain).Set(Int32Value(fixture.allocator, 9)).IsOk());
    source.OnResetToDefault(plain);
    REQUIRE(source.ReadField(plain, read).IsOk());
    CHECK(read.signedInteger == 5);

    // 편집 조건은 필드의 것이다.
    FieldValue off(fixture.allocator);
    off.kind = ValueKind::Bool;
    off.boolean = false;
    REQUIRE(source.Handle(RowKey(source, "LOD/Active")).Set(off).IsOk());
    CHECK(!Describe(source, count).enabled);
}

// 대상마다 원소 수가 달라도 모두 있는 번호면 행이 있고, 하나라도 없으면 행이 없다(Warning은 한 번).
TEST(InspectorPathRow_TargetsWithDifferentCounts) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle two = fixture.MakeProbe<InspectorPathProbeComponent>();
    const ObjectHandle one = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!two.IsNull());
    REQUIRE(!one.IsNull());
    AddEntries(fixture, two, 2);
    AddEntries(fixture, one, 1);
    const RowSpec rows[] = {{.tag = "Both", .field = "entries[0].size"},
                            {.tag = "Only", .field = "entries[1].size"}};
    PathLayout layout{.rows = rows};
    SourceSetup setup(fixture, layout);
    InspectorSource& source = setup.source;
    const ObjectHandle targets[] = {two, one};
    WarningCapture logs;
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(logs.Take() == 1u);
    const uint64 both = RowKey(source, "LOD/Both");
    REQUIRE(both != 0u);
    CHECK(RowKey(source, "LOD/Only") == 0u);
    REQUIRE(source.Rebuild().IsOk());
    CHECK(logs.Take() == 0u);
    REQUIRE(source.Handle(both).Set(FloatValue(fixture.allocator, 4.0f)).IsOk());
    CHECK(EntrySize(fixture, two, 0) == 4.0f);
    CHECK(EntrySize(fixture, one, 0) == 4.0f);

    // 모자란 대상에 원소가 생기면 행이 나타난다.
    InspectorSource other(fixture.allocator);
    const ObjectHandle shorter[] = {one};
    REQUIRE(other.SetTargets(fixture.Targets(shorter)).IsOk());
    REQUIRE(other.Handle(other.FindKey(EntriesRow)).EditContainer(ContainerOp::Add).IsOk());
    source.ReadValues();
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Only") != 0u);
}

// 원소 수가 바뀌면 다시 짓기 전까지 읽기는 비고 쓰기는 거절이다. 다시 지으면 앞 원소가 지워져
// 번호가 다른 원소를 가리켜도 옛 키로는 쓰지 못한다. 실행 취소로 원소가 돌아오고 사라져도 행이
// 따른다.
TEST(InspectorPathRow_ElementCountChanges) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    AddEntries(fixture, probe, 3);
    const RowSpec rows[] = {{.tag = "Size", .field = "entries[1].size"},
                            {.tag = "Limits", .field = "entries[1].limits"},
                            {.tag = "Last", .field = "entries[2].size"}};
    PathLayout layout{.rows = rows};
    SourceSetup setup(fixture, layout);
    InspectorSource& source = setup.source;
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 size = RowKey(source, "LOD/Size");
    const uint64 low = RowKey(source, "LOD/Limits/low");
    REQUIRE(size != 0u);
    REQUIRE(low != 0u);
    CHECK(RowKey(source, "LOD/Last") != 0u);

    DeleteElsewhere(fixture, probe, 0);
    source.ReadValues();
    CHECK(source.StructureChanged());
    FieldValue read(fixture.allocator);
    CHECK(source.ReadField(size, read).Error() == ErrorCode::NotReady);
    CHECK(Describe(source, size).valueText.IsEmpty());
    CHECK(!source.CanWrite(size));
    const FieldValue nine = FloatValue(fixture.allocator, 9.0f);
    CHECK(source.Handle(size).Set(nine).Error() == ErrorCode::PermissionDenied);
    CHECK(source.Handle(low).Set(Int32Value(fixture.allocator, 9)).Error() ==
          ErrorCode::PermissionDenied);

    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.Handle(size).Set(nine).Error() == ErrorCode::NotFound);
    const uint64 moved = RowKey(source, "LOD/Size");
    REQUIRE(moved != 0u);
    CHECK(moved != size);
    REQUIRE(source.ReadField(moved, read).IsOk());
    CHECK(read.float32 == 30.0f);
    CHECK(EntrySize(fixture, probe, 1) == 30.0f);
    CHECK(RowKey(source, "LOD/Last") == 0u);

    // 번호가 없어지면 행도 없다. 실행 취소가 되살린다.
    DeleteElsewhere(fixture, probe, 0);
    source.ReadValues();
    REQUIRE(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Size") == 0u);
    CHECK(RowKey(source, "LOD/Limits") == 0u);
    REQUIRE(fixture.commands.Undo(UndoHeader(fixture)).IsSuccess());
    source.ReadValues();
    REQUIRE(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Size") == moved);

    // 원소를 더한 것을 실행 취소하면 그 행이 사라진다.
    REQUIRE(source.Handle(source.FindKey(EntriesRow)).EditContainer(ContainerOp::Add).IsOk());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Last") != 0u);
    REQUIRE(fixture.commands.Undo(UndoHeader(fixture)).IsSuccess());
    source.ReadValues();
    REQUIRE(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Last") == 0u);
}

// 글자를 편집하던 중에 앞 원소가 지워지면 초점을 잃을 때의 확정이 다른 원소에 쓰이지 않는다.
TEST(InspectorPathRow_CommitAfterElementDeleted) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    AddEntries(fixture, probe, 3);
    WithPaths(fixture, probe, [](InspectorPathProbeComponent& value) noexcept {
        CHECK(value.entries[1].label.TryAssign("second").IsOk());
        CHECK(value.entries[2].label.TryAssign("third").IsOk());
    });
    Editors editors(fixture);
    REQUIRE(editors.ready);
    const RowSpec rows[] = {{.tag = "Label", .field = "entries[1].label"}};
    PathLayout layout{.rows = rows};
    const InspectorInstanceLayout instances[] = {layout.Instance()};
    auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                  editors.shaper, ui::Platform{});
    REQUIRE(made.IsOk());
    InspectorView& view = *made.Value();
    REQUIRE(view.Initialize({.editors = &editors.registry, .instanceLayouts = instances}).IsOk());
    const ObjectHandle targets[] = {probe};
    REQUIRE(view.SetTargets(fixture.Targets(targets)).IsOk());
    auto overlay = SharedPtr<ui::Overlay>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(overlay.IsOk());
    REQUIRE(overlay.Value()->TryAddChild(made.Value()).IsOk());
    ui::Application app(fixture.allocator);
    app.SetRoot(overlay.Value());
    const auto frame = [&]() noexcept {
        app.BeginFrame();
        return app.PrepareLayout(ui::Geometry::Root(PathTestView, {}), 1).IsOk();
    };
    REQUIRE(frame());
    ui::EditableTextBox* box = FindTextBox(*overlay.Value(), "second");
    REQUIRE(box != nullptr);
    REQUIRE(app.SetFocus(0, box->Editor()).IsOk());
    REQUIRE(box->Editor().SetText("typed").IsOk());

    DeleteElsewhere(fixture, probe, 0);
    view.FlushPending();
    REQUIRE(frame());
    (void)app.SetFocus(0, SharedPtr<ui::Element>{});
    REQUIRE(frame());
    WithPaths(fixture, probe, [](InspectorPathProbeComponent& value) noexcept {
        REQUIRE(value.entries.Size() == 2u);
        CHECK(value.entries[0].label.View() == StringView("second"));
        CHECK(value.entries[1].label.View() == StringView("third"));
    });
    CHECK(FindTextBox(*overlay.Value(), "third") != nullptr);
    CHECK(FindTextBox(*overlay.Value(), "typed") == nullptr);
    app.Shutdown();
}

// 맞지 않는 경로는 그 행만 없고 행마다 Warning 한 번이다. 다른 행은 그대로고, 그 행뿐인 묶음 밖
// 범주는 생기지 않는다.
TEST(InspectorPathRow_InvalidPaths) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    AddEntries(fixture, probe, 1);
    const RowSpec bad[] = {{.tag = "Syntax", .field = "entries["},
                           {.tag = "Unknown", .field = "entries[0].missing"},
                           {.tag = "NotShown", .field = "entries[0].internal"},
                           {.tag = "Element", .field = "entries[0]"},
                           {.tag = "NoIndex", .field = "entries.size"},
                           {.tag = "PastEnd", .field = "entries[4].size"},
                           {.tag = "MapKey", .field = "table[1].low"},
                           {.tag = "Inside", .field = "single.extra.low"}};
    {
        PathLayout layout{.rows = bad};
        SourceSetup setup(fixture, layout);
        const ObjectHandle targets[] = {probe};
        WarningCapture logs;
        REQUIRE(setup.source.SetTargets(fixture.Targets(targets)).IsOk());
        CHECK(logs.Take() == 8u);
        CHECK(RowKey(setup.source, "LOD") == 0u);
        CHECK(RowKey(setup.source, "Paths/plain") != 0u);
        REQUIRE(setup.source.Rebuild().IsOk());
        CHECK(logs.Take() == 0u);
    }

    const RowSpec mixed[] = {bad[1], {.tag = "Good", .field = "plain"}};
    PathLayout layout{.children = mixed};
    SourceSetup setup(fixture, layout);
    const ObjectHandle targets[] = {probe};
    REQUIRE(setup.source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(setup.source.ChildCount(RowKey(setup.source, "LOD/Group")) == 1u);
}

// objects를 준 행은 보기 대상이 아니라 그 객체들의 필드다: 읽기·쓰기·되돌리기·실행 취소가 그
// 객체에만 가고, 같은 필드의 보기 대상 행과 키가 다르다. 문서에 없는 객체뿐이면 그 행만 없다.
TEST(InspectorPathRow_OwnObjects) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle shown = fixture.MakeProbe<InspectorPathProbeComponent>();
    const ObjectHandle first = fixture.MakeProbe<InspectorPathProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!shown.IsNull() && !first.IsNull() && !second.IsNull());
    AddEntries(fixture, second, 1);
    const auto plain = [&](ObjectHandle probe) noexcept {
        int32 value = 0;
        WithPaths(fixture, probe,
                  [&](InspectorPathProbeComponent& probed) noexcept { value = probed.plain; });
        return value;
    };
    const ObjectHandle one[] = {first};
    const ObjectHandle both[] = {first, second};
    const ObjectHandle entry[] = {second};
    const ObjectHandle missing[] = {ObjectHandle{}};
    const RowSpec rows[] = {{.tag = "Shown", .field = "plain"},
                            {.tag = "One", .field = "plain", .objects = one},
                            {.tag = "Both", .field = "plain", .objects = both},
                            {.tag = "Entry", .field = "entries[0].size", .objects = entry},
                            {.tag = "Missing", .field = "plain", .objects = missing}};
    PathLayout layout{.rows = rows, .children = Span<const RowSpec>(rows, 2)};
    SourceSetup setup(fixture, layout);
    InspectorSource& source = setup.source;
    const ObjectHandle targets[] = {shown};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 own = RowKey(source, "LOD/One");
    const uint64 all = RowKey(source, "LOD/Both");
    const uint64 child = RowKey(source, "LOD/Group/One");
    REQUIRE(own != 0u && all != 0u && child != 0u);
    CHECK(own != RowKey(source, "LOD/Shown"));
    CHECK(RowKey(source, "LOD/Missing") == 0u);

    REQUIRE(source.Handle(own).Set(Int32Value(fixture.allocator, 31)).IsOk());
    CHECK(plain(first) == 31 && plain(second) == 5 && plain(shown) == 5);
    source.ReadValues();
    CHECK(Describe(source, own).differsFromDefault);
    CHECK(!Describe(source, RowKey(source, "LOD/Shown")).differsFromDefault);
    FieldValue read(fixture.allocator);
    REQUIRE(source.ReadField(child, read).IsOk());
    CHECK(read.signedInteger == 31);
    auto mixed = source.ReadField(all, read);
    CHECK(mixed.IsOk() && mixed.Value() == editor::InspectorValueState::Multiple);

    REQUIRE(source.Handle(all).Set(Int32Value(fixture.allocator, 32)).IsOk());
    CHECK(plain(first) == 32 && plain(second) == 32 && plain(shown) == 5);
    REQUIRE(fixture.commands.Undo(UndoHeader(fixture)).IsSuccess());
    CHECK(plain(first) == 31 && plain(second) == 5);
    source.ReadValues();
    source.OnResetToDefault(own);
    CHECK(plain(first) == 5);

    // 배열을 지나는 경로도 제 대상의 원소 수를 본다.
    REQUIRE(RowKey(source, "LOD/Entry") != 0u);
    REQUIRE(
        source.Handle(RowKey(source, "LOD/Entry")).Set(FloatValue(fixture.allocator, 3.0f)).IsOk());
    CHECK(EntrySize(fixture, second, 0) == 3.0f);
    DeleteElsewhere(fixture, second, 0);
    source.ReadValues();
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Entry") == 0u);
    CHECK(RowKey(source, "LOD/One") == own);
}

// 두 번 누르기는 그 행과 자식 행에서 그 행의 콜백을 부른다. 받는 행이 없는 배치는 받지 않는다.
TEST(InspectorPathRow_DoubleClick) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    uint32 plain = 0;
    uint32 limits = 0;
    const RowSpec rows[] = {{.tag = "Plain", .field = "plain", .doubleClicks = &plain},
                            {.tag = "Limits", .field = "single.limits", .doubleClicks = &limits},
                            {.tag = "Other", .field = "rare"}};
    PathLayout layout{.rows = rows};
    SourceSetup setup(fixture, layout);
    InspectorSource& source = setup.source;
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(source.TakesDoubleClicks());
    source.DoubleClick(RowKey(source, "LOD/Plain"));
    CHECK(plain == 1 && limits == 0);
    source.DoubleClick(RowKey(source, "LOD/Limits/low"));
    CHECK(plain == 1 && limits == 1);
    source.DoubleClick(RowKey(source, "LOD/Other"));
    source.DoubleClick(RowKey(source, "Paths/plain"));
    source.DoubleClick(RowKey(source, "LOD"));
    source.DoubleClick(0);
    CHECK(plain == 1 && limits == 1);

    layout.rows = Span<const RowSpec>(&rows[2], 1);
    REQUIRE(source.Rebuild().IsOk());
    CHECK(!source.TakesDoubleClicks());
}

// ST6d9: InstancedStruct 필드를 지나는 경로는 지금 담긴 struct의 멤버로 풀린다. 그 안의 struct
// 멤버와 배열 원소 멤버도 보통 행처럼 읽고 쓰고 실행 취소한다. 바깥 필드를 숨겨도 행은 보이고, 바깥
// 필드가 보기 전용이면 행도 그렇다.
TEST(InspectorPathRow_InstancedMembers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    FillBoxes(fixture, probe);
    const RowSpec rows[] = {{.tag = "Size", .field = "boxed.size"},
                            {.tag = "Low", .field = "boxed.limits.low"},
                            {.tag = "Step", .field = "boxed.steps[0].low"},
                            {.tag = "Steps", .field = "boxed.steps"},
                            {.tag = "Shown", .field = "boxedShown.size"}};
    PathLayout layout{.rows = rows, .hidden = "boxed"};
    SourceSetup setup(fixture, layout);
    InspectorSource& source = setup.source;
    const ObjectHandle targets[] = {probe};
    WarningCapture logs;
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(logs.Take() == 0u);
    CHECK(RowKey(source, "Paths/boxed") == 0u);

    const uint64 size = RowKey(source, "LOD/Size");
    const uint64 step = RowKey(source, "LOD/Step");
    REQUIRE(size != 0u && step != 0u);
    CHECK(Describe(source, size).displayName.text.SourcePattern() == StringView("Size"));
    CHECK(source.CanWrite(size));
    REQUIRE(source.Handle(size).Set(FloatValue(fixture.allocator, 3.0f)).IsOk());
    REQUIRE(source.Handle(step).Set(Int32Value(fixture.allocator, 8)).IsOk());
    REQUIRE(source.Handle(RowKey(source, "LOD/Low")).Set(Int32Value(fixture.allocator, 4)).IsOk());
    const auto matches = [&](float wantedSize, int32 wantedStep, int32 wantedLow) noexcept {
        bool same = false;
        WithPaths(fixture, probe, [&](InspectorPathProbeComponent& value) noexcept {
            const InspectorPathEntry* entry = value.boxed.Get<InspectorPathEntry>();
            same = entry != nullptr && entry->size == wantedSize && entry->steps.Size() == 1 &&
                   entry->steps[0].low == wantedStep && entry->limits.low == wantedLow;
        });
        return same;
    };
    CHECK(matches(3.0f, 8, 4));
    source.ReadValues();
    CHECK(!source.StructureChanged());
    for (uint32 undo = 0; undo < 3; ++undo) {
        REQUIRE(fixture.commands.Undo(UndoHeader(fixture)).IsSuccess());
    }

    CHECK(matches(1.0f, 0, 0));
    source.ReadValues();
    FieldValue read(fixture.allocator);
    REQUIRE(source.ReadField(size, read).IsOk());
    CHECK(read.float32 == 1.0f);

    const uint64 shown = RowKey(source, "LOD/Shown");
    REQUIRE(shown != 0u);
    CHECK(Describe(source, shown).readOnly && !source.CanWrite(shown));

    // 담긴 struct 안 배열의 원소 수가 바뀌면 다시 짓는다.
    REQUIRE(source.Handle(RowKey(source, "LOD/Steps")).EditContainer(ContainerOp::Clear).IsOk());
    source.ReadValues();
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(RowKey(source, "LOD/Step") == 0u);
    CHECK(RowKey(source, "LOD/Size") == size);
}

// ST6d9: 비었거나 담긴 형이 대상마다 다르면 알리지 않고 행이 없다. 형이 바뀌면 다시 짓고, 담긴
// struct에 없는 이름은 Warning이다.
TEST(InspectorPathRow_InstancedTypeChanges) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorPathProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    const RowSpec rows[] = {{.tag = "Size", .field = "boxed.size"},
                            {.tag = "Plain", .field = "plain"}};
    PathLayout layout{.rows = rows};
    SourceSetup setup(fixture, layout);
    InspectorSource& source = setup.source;
    const ObjectHandle targets[] = {first, second};
    WarningCapture logs;
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const auto rebuilt = [&]() noexcept {
        source.ReadValues();
        return source.StructureChanged() && source.Rebuild().IsOk();
    };
    CHECK(RowKey(source, "LOD/Size") == 0u && RowKey(source, "LOD/Plain") != 0u);

    // 한 대상만 차 있으면 형이 다르다.
    FillBoxes(fixture, first);
    CHECK(rebuilt());
    CHECK(RowKey(source, "LOD/Size") == 0u);
    CHECK(logs.Take() == 0u);
    FillBoxes(fixture, second);
    CHECK(rebuilt());
    const uint64 size = RowKey(source, "LOD/Size");
    REQUIRE(size != 0u);
    REQUIRE(source.Handle(size).Set(FloatValue(fixture.allocator, 6.0f)).IsOk());
    for (const ObjectHandle target : targets) {
        WithPaths(fixture, target, [](InspectorPathProbeComponent& value) noexcept {
            const InspectorPathEntry* entry = value.boxed.Get<InspectorPathEntry>();
            CHECK(entry != nullptr && entry->size == 6.0f);
        });
    }

    CHECK(logs.Take() == 0u);
    FillOtherBox(fixture, first);
    CHECK(rebuilt());
    CHECK(RowKey(source, "LOD/Size") == 0u);
    CHECK(logs.Take() == 0u);
    // 모두 다른 형이면 그 형에 없는 이름이다.
    FillOtherBox(fixture, second);
    CHECK(rebuilt());
    CHECK(RowKey(source, "LOD/Size") == 0u);
    CHECK(logs.Take() == 1u);
}

// 작성기 규칙: 경로 행은 이름·칸 공장 없이 되고, 필드 행의 동작을 다시 정하면 InvalidArgument다.
TEST(InspectorPathRow_BuilderRules) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto lease = fixture.types.Acquire(GeneratedType<InspectorPathProbeComponent>::Id());
    REQUIRE(lease.IsOk());
    const ObjectAccessContext access = fixture.world->Access();
    InspectorLayoutBuilder layout(fixture.allocator, lease.Value(), {}, fixture.world->Objects(),
                                  access);
    const auto errorOf = [&](InspectorCustomRow&& row) noexcept {
        row.tag = "Row";
        row.field = "plain";
        auto added = layout.AddCustomRow("LOD", Move(row));
        return added ? ErrorCode::None : added.Error();
    };
    const auto blank = [](Allocator&) noexcept {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::Unsupported);
    };
    const auto act = []() noexcept {};
    const auto yes = []() noexcept { return true; };
    InspectorCustomRow row;
    row.makeName = InspectorRowFactory::CreateLambda(blank);
    CHECK(errorOf(Move(row)) == ErrorCode::InvalidArgument);
    row = InspectorCustomRow{};
    row.makeWholeRow = InspectorRowFactory::CreateLambda(blank);
    CHECK(errorOf(Move(row)) == ErrorCode::InvalidArgument);
    row = InspectorCustomRow{};
    row.copy = Delegate<void()>::CreateLambda(act);
    CHECK(errorOf(Move(row)) == ErrorCode::InvalidArgument);
    row = InspectorCustomRow{};
    row.canPaste = Delegate<bool()>::CreateLambda(yes);
    CHECK(errorOf(Move(row)) == ErrorCode::InvalidArgument);
    row = InspectorCustomRow{};
    row.reset = Delegate<void()>::CreateLambda(act);
    CHECK(errorOf(Move(row)) == ErrorCode::InvalidArgument);
    row = InspectorCustomRow{};
    InspectorRowMenuItem items[1];
    items[0].label = Text::FromValue("Item");
    items[0].execute = Delegate<void()>::CreateLambda(act);
    row.menuItems = items;
    CHECK(errorOf(Move(row)) == ErrorCode::InvalidArgument);
    // 끌기 범위와 자식 이름은 경로 행만 받는다.
    row = InspectorCustomRow{};
    row.tag = "Plain";
    row.name = Text::FromValue("Plain");
    row.makeValue = InspectorRowFactory::CreateLambda(blank);
    row.slider = editor::InspectorSliderRange{.low = 0.0, .high = 1.0};
    CHECK(layout.AddCustomRow("LOD", Move(row)).Error() == ErrorCode::InvalidArgument);
    row.slider = {};
    Text names[] = {Text::FromValue("X")};
    row.childNames = names;
    CHECK(layout.AddCustomRow("LOD", Move(row)).Error() == ErrorCode::InvalidArgument);
    row.childNames = {};
    row.hidesToggle = true;
    CHECK(layout.AddCustomRow("LOD", Move(row)).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.Customs().IsEmpty());

    CHECK(errorOf(InspectorCustomRow{}) == ErrorCode::None);
    CHECK(errorOf(InspectorCustomRow{}) == ErrorCode::AlreadyExists);
    REQUIRE(layout.Customs().Size() == 1u);
    CHECK(layout.Customs()[0].field.View() == StringView("plain"));

    CHECK(layout.SetShowAdvanced("", true).Error() == ErrorCode::InvalidArgument);
    CHECK(!layout.ShowAdvancedOf("Paths"));
    CHECK(layout.SetShowAdvanced("Paths", true).IsOk());
    CHECK(layout.SetShowAdvanced("Paths", false).IsOk());
    REQUIRE(layout.ShowAdvancedOf("Paths").HasValue());
    CHECK(!layout.ShowAdvancedOf("Paths").Value());
}

// ST6d10: struct의 필드마다 선언 차례로 경로 행을 하나씩 더한다. 범주가 없는 필드와 거른 필드는
// 빠지고 고급 필드는 고급 행이다. 빈 경로는 기준 타입 자신이다.
TEST(InspectorPathRow_StructFieldRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto lease = fixture.types.Acquire(GeneratedType<InspectorPathProbeComponent>::Id());
    REQUIRE(lease.IsOk());
    const ObjectAccessContext access = fixture.world->Access();
    const auto make = [&]() noexcept {
        return InspectorLayoutBuilder(fixture.allocator, lease.Value(), {},
                                      fixture.world->Objects(), access);
    };
    const TypeSchema& schema = GeneratedType<InspectorPathProbeComponent>::Schema();
    InspectorLayoutBuilder inner = make();
    REQUIRE(editor::AddStructFieldRows(inner, {.path = "value.items[2]", .schema = &schema}));
    constexpr StringView Names[] = {"entries", "single", "pair",  "tint",      "table",
                                    "plain",   "rare",   "boxed", "boxedShown"};
    const Span<const StringView> names(Names);
    usize found = 0;
    for (const InspectorLayoutBuilder::Custom& row : inner.Customs()) {
        // 부모(Component)의 필드는 다른 범주다.
        if (row.category.View() != StringView("Paths")) {
            continue;
        }

        REQUIRE(found < names.Size());
        const StringView name = names[found++];
        CHECK(row.tag.View() == name);
        CHECK(row.row.advanced == (name == StringView("rare")));
        CHECK(row.field.View().StartsWith("value.items[2]."));
        CHECK(row.field.View().EndsWith(name));
    }

    CHECK(found == names.Size());

    CHECK(inner.CategoryDisplayNameOf("Paths") != nullptr);

    InspectorLayoutBuilder own = make();
    REQUIRE(editor::AddStructFieldRows(
        own, {.schema = &schema,
              .filter = Delegate<bool(const FieldSchema&)>::CreateLambda(
                  [](const FieldSchema& field) noexcept {
                      const Span<const char> name = EffectiveToolName(field);
                      return StringView(name.Data(), name.Size()) == StringView("plain");
                  })}));
    REQUIRE(own.Customs().Size() == 1u);
    CHECK(own.Customs()[0].field.View() == StringView("plain"));

    // 범주가 없는 필드뿐이면 행이 없다. 묶음 범주("A|B")는 받지 않는다.
    InspectorLayoutBuilder none = make();
    CHECK(editor::AddStructFieldRows(
              none, {.path = "single", .schema = &GeneratedType<InspectorPathEntry>::Schema()})
              .IsOk());
    CHECK(none.Customs().IsEmpty());
    CHECK(editor::AddStructFieldRows(
              none, {.schema = &GeneratedType<world_fixture::InspectorProbeComponent>::Schema()})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(editor::AddStructFieldRows(none, {}).Error() == ErrorCode::InvalidArgument);
}

// SetShowAdvanced는 저장된 펼침보다 먼저고, 다시 지을 때마다 그 값으로 돌아간다. 사용자가 누른
// 펼침은 다음 다시 짓기까지 남고, 배치가 정한 값은 펼침 기억을 바꾸지 않는다.
TEST(InspectorPathRow_ShowAdvanced) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    Editors editors(fixture);
    REQUIRE(editors.ready);
    constexpr StringView AdvancedKey = "InspectorPathProbeComponent/Paths/Advanced";
    for (int pass = 0; pass < 2; ++pass) {
        const bool wanted = pass == 0;
        InspectorViewState state(fixture.allocator);
        REQUIRE(state.SetExpansion(AdvancedKey, !wanted).IsOk());
        PathLayout layout{.pathsAdvanced = wanted};
        const InspectorInstanceLayout instances[] = {layout.Instance()};
        auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                      editors.shaper, ui::Platform{});
        REQUIRE(made.IsOk());
        InspectorView& view = *made.Value();
        REQUIRE(
            view.Initialize(
                    {.editors = &editors.registry, .state = &state, .instanceLayouts = instances})
                .IsOk());
        const ObjectHandle targets[] = {probe};
        REQUIRE(view.SetTargets(fixture.Targets(targets)).IsOk());
        ui::PropertyGrid& grid = *view.Grid();
        const uint64 category = view.FindField("InspectorPathProbeComponent/Paths").Key();
        REQUIRE(category != 0u);
        CHECK(grid.IsAdvancedExpanded(category) == wanted);

        // 값만 바뀐 다시 읽기는 사용자의 펼침을 건드리지 않는다.
        REQUIRE(grid.SetAdvancedExpanded(category, !wanted).IsOk());
        REQUIRE(view.FindField("InspectorPathProbeComponent/Paths/plain")
                    .Set(Int32Value(fixture.allocator, 40 + pass))
                    .IsOk());
        view.FlushPending();
        CHECK(grid.IsAdvancedExpanded(category) != wanted);

        REQUIRE(view.SetTargets(fixture.Targets(targets)).IsOk());
        CHECK(grid.IsAdvancedExpanded(category) == wanted);
        CHECK(state.Expansion(AdvancedKey).ValueOr(wanted) != wanted);
    }
}

// expandOnBuild는 사용자가 접은 묶음을 그 짓기에서 펼치고 기억한다. 주지 않은 짓기는 접힘을 둔다.
TEST(InspectorPathRow_GroupExpandsOnBuild) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    constexpr StringView GroupKey = "InspectorPathProbeComponent/LOD/Group";
    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorViewState state(fixture.allocator);
    const RowSpec children[] = {{.tag = "Plain", .field = "plain"}};
    PathLayout layout{.children = children};
    const InspectorInstanceLayout instances[] = {layout.Instance()};
    auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                  editors.shaper, ui::Platform{});
    REQUIRE(made.IsOk());
    InspectorView& view = *made.Value();
    REQUIRE(view.Initialize(
                    {.editors = &editors.registry, .state = &state, .instanceLayouts = instances})
                .IsOk());
    const ObjectHandle targets[] = {probe};
    REQUIRE(view.SetTargets(fixture.Targets(targets)).IsOk());
    ui::PropertyGrid& grid = *view.Grid();
    const auto isExpanded = [&]() noexcept {
        return grid.IsExpanded(view.FindField(GroupKey).Key());
    };
    REQUIRE(grid.SetExpanded(view.FindField(GroupKey).Key(), false).IsOk());
    REQUIRE(view.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(!isExpanded());

    layout.expandGroup = true;
    REQUIRE(view.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(isExpanded());
    CHECK(state.Expansion(GroupKey).ValueOr(false));

    // 다음 짓기부터는 사용자가 접은 그대로다.
    layout.expandGroup = false;
    REQUIRE(grid.SetExpanded(view.FindField(GroupKey).Key(), false).IsOk());
    REQUIRE(view.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(!isExpanded());
}

// currentName은 다시 짓지 않고 바뀐 이름을 준다. 빈 이름을 주면 지을 때의 이름이다.
TEST(InspectorPathRow_GroupAsksItsCurrentName) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorPathProbeComponent>();
    REQUIRE(!probe.IsNull());
    const RowSpec children[] = {{.tag = "Plain", .field = "plain"}};
    PathLayout layout{.children = children, .currentName = "First"};
    SourceSetup setup(fixture, layout);
    InspectorSource& source = setup.source;
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 group = RowKey(source, "LOD/Group");
    REQUIRE(group != 0u);
    const auto isNamed = [&](StringView name) noexcept {
        ui::PropertyGridItem item;
        return source.Describe(group, item) && item.displayName.text.SourcePattern() == name;
    };
    CHECK(isNamed("First"));
    const uint32 customizes = layout.customizes;
    layout.currentName = "Second";
    CHECK(isNamed("Second") && layout.customizes == customizes);
    layout.currentName = {};
    CHECK(isNamed("Group"));
}

} // namespace inspector_path_row_tests_file

#endif
