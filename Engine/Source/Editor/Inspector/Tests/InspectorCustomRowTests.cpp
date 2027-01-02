#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Inspector/InspectorViewState.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuRow.h>

// Inspector 사용자 정의 행·인스턴스 배치 시험이다(Docs/Design/RocksStrata 29장 ST6d 세부 6 ST6d4 —
// 창 없이): 인스턴스 배치가 같은 타입 등록부 배치 대신 쓰이고 조상 등록부 배치는 남음, 필드 없는 새
// 범주(표시 이름·없으면 이름 그대로), SortCategories, 범주 안 순서(사용자 정의 → 필드), 묶음 머리·
// 자식·처음 접힘, 칸 공장이 묶기마다 불림, 활성·검색 글자·복사·붙여넣기 delegate, 보임 바뀜이 다시
// 읽기 뒤 구조 바뀜, 작성기 규칙(중복·인자·상한·실패 배치 되돌림), 다시 짓기 요청(보기 — 다시
// customize, 보기 소멸 뒤 무시), 같은 타입 인스턴스 배치 둘은 InvalidArgument, 범주 머리 내용·행
// 메뉴 항목·묶음 머리 복사(ST6d6).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_custom_row_tests_file {

using editor::InspectorCategoryPriority;
using editor::InspectorClassLayouts;
using editor::InspectorCustomGroup;
using editor::InspectorCustomRow;
using editor::InspectorInstanceLayout;
using editor::InspectorLayoutBuilder;
using editor::InspectorRefreshRequest;
using editor::InspectorRowFactory;
using editor::InspectorRowMenuItem;
using editor::InspectorSource;
using editor::InspectorValueEditors;
using editor::InspectorView;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorProbeChildComponent;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr StringView LayoutOwner = "CustomRowTests";
// 행 메뉴 시험의 화면 크기다(LOD0 범주가 맨 앞이라 모든 행이 보인다).
constexpr Vec2 MenuTestView{420, 600};

using CustomizeDelegate = Delegate<Result<void>(InspectorLayoutBuilder&)>;

Result<SharedPtr<ui::Element>> MakeBlank(Allocator& allocator) noexcept {
    auto made = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!made) {
        return Result<SharedPtr<ui::Element>>::Failure(made.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(made.Value());
}

InspectorCustomRow BlankRow(StringView tag) noexcept {
    InspectorCustomRow row;
    row.tag = tag;
    row.name = Text::FromValue(tag);
    row.makeValue = InspectorRowFactory::CreateStatic(&MakeBlank);
    return row;
}

// 상태를 가진 배치다(인스턴스 배치 — 창이 쥐는 배치 객체 자리).
struct LayoutState {
    uint32 customizeCalls = 0;
    uint32 valueCalls = 0;
    uint32 copies = 0;
    uint32 pastes = 0;
    bool rowShown = true;
    bool rowEnabled = true;
    bool pasteAllowed = false;
    InspectorRefreshRequest refresh;

    Result<SharedPtr<ui::Element>> MakeCountedValue(Allocator& allocator) noexcept {
        ++valueCalls;
        return MakeBlank(allocator);
    }

    bool Shown() noexcept {
        return rowShown;
    }

    bool Enabled() noexcept {
        return rowEnabled;
    }

    void Copy() noexcept {
        ++copies;
    }

    void Paste() noexcept {
        ++pastes;
    }

    bool CanPaste() noexcept {
        return pasteAllowed;
    }

    // 새 범주 LOD0(표시 이름 "LOD 0")·이름 없는 범주 Bare·Rendering 맨 앞 사용자 정의 행·묶음과
    // 범주 순서다.
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept {
        ++customizeCalls;
        refresh = layout.RefreshRequest();
        if (auto edited = layout.EditCategory("LOD0", InspectorCategoryPriority::Default,
                                              Text::FromValue("LOD 0"));
            !edited) {
            return edited;
        }

        InspectorCustomRow counted = BlankRow("Counted");
        counted.filterText = Text::FromValue("Material Slot");
        counted.toolTip = Text::FromValue("Counted tip");
        counted.makeNameExtension = InspectorRowFactory::CreateStatic(&MakeBlank);
        counted.makeValue = InspectorRowFactory::CreateRaw(this, &LayoutState::MakeCountedValue);
        counted.enabled = Delegate<bool()>::CreateRaw(this, &LayoutState::Enabled);
        counted.copy = Delegate<void()>::CreateRaw(this, &LayoutState::Copy);
        counted.paste = Delegate<void()>::CreateRaw(this, &LayoutState::Paste);
        counted.canPaste = Delegate<bool()>::CreateRaw(this, &LayoutState::CanPaste);
        if (auto added = layout.AddCustomRow("LOD0", Move(counted)); !added) {
            return added;
        }

        InspectorCustomRow hidden = BlankRow("Toggled");
        hidden.visible = Delegate<bool()>::CreateRaw(this, &LayoutState::Shown);
        if (auto added = layout.AddCustomRow("LOD0", Move(hidden)); !added) {
            return added;
        }

        InspectorCustomRow whole;
        whole.tag = "Whole";
        whole.name = Text::FromValue("Whole");
        whole.makeWholeRow = InspectorRowFactory::CreateStatic(&MakeBlank);
        whole.editsTargets = true;
        if (auto added = layout.AddCustomRow("LOD0", Move(whole)); !added) {
            return added;
        }

        InspectorCustomRow children[] = {BlankRow("Section0"), BlankRow("Section1")};
        InspectorCustomGroup sections;
        sections.tag = "Sections";
        sections.name = Text::FromValue("Sections");
        sections.initiallyCollapsed = true;
        sections.rows = Span<InspectorCustomRow>(children, 2);
        if (auto added = layout.AddCustomGroup("LOD0", Move(sections)); !added) {
            return added;
        }

        InspectorCustomRow openChildren[] = {BlankRow("Material0")};
        InspectorCustomGroup materials;
        materials.tag = "Materials";
        materials.name = Text::FromValue("Materials");
        materials.toolTip = Text::FromValue("Materials tip");
        materials.rows = Span<InspectorCustomRow>(openChildren, 1);
        if (auto added = layout.AddCustomGroup("Bare", Move(materials)); !added) {
            return added;
        }

        if (auto added = layout.AddCustomRow("Rendering", BlankRow("Lead")); !added) {
            return added;
        }

        if (auto added = layout.AddCustomRow("Bare", BlankRow("Only")); !added) {
            return added;
        }

        // Internal은 fixture가 숨긴 범주다(HideCategories — 무시된다).
        const StringView order[] = {"Internal", "Rendering", "LOD0"};
        return layout.SortCategories(order);
    }

    // Rendering을 Important로 둔다(등록부의 파생 배치 대신 — 조상 배치의 이름 "Look"은 남는다).
    Result<void> CustomizeRenderingFirst(InspectorLayoutBuilder& layout) noexcept {
        ++customizeCalls;
        return layout.EditCategory("Rendering", InspectorCategoryPriority::Important);
    }
};

Result<void> LayoutNamedRendering(InspectorLayoutBuilder& layout) noexcept {
    return layout.EditCategory("Rendering", InspectorCategoryPriority::Uncommon,
                               Text::FromValue("Look"));
}

Result<void> LayoutChildUncommon(InspectorLayoutBuilder& layout) noexcept {
    return layout.EditCategory("Rendering", InspectorCategoryPriority::Uncommon);
}

StringView RootName(const InspectorSource& source, uint32 index) noexcept {
    return Describe(source, source.RootKey(index)).displayName.text.SourcePattern();
}

uint32 RootIndex(const InspectorSource& source, StringView name) noexcept {
    for (uint32 index = 0; index < source.RootCount(); ++index) {
        if (RootName(source, index) == name) {
            return index;
        }
    }

    return source.RootCount();
}

// 작성기 규칙 시험의 결과다(배치 함수 안에서 채운다).
struct RuleResults {
    ErrorCode emptyCategory = ErrorCode::None;
    ErrorCode emptyTag = ErrorCode::None;
    ErrorCode slashTag = ErrorCode::None;
    ErrorCode pathCategory = ErrorCode::None;
    ErrorCode noName = ErrorCode::None;
    ErrorCode noGroupName = ErrorCode::None;
    ErrorCode noFactory = ErrorCode::None;
    ErrorCode duplicate = ErrorCode::None;
    ErrorCode groupDuplicateChild = ErrorCode::None;
    ErrorCode rowOverflow = ErrorCode::None;
    ErrorCode groupOverflow = ErrorCode::None;
    ErrorCode emptySortName = ErrorCode::None;
    bool rowKeptOnFailure = false;
    usize recorded = 0;

    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept {
        auto errorOf = [](Result<void> result) noexcept {
            return result ? ErrorCode::None : result.Error();
        };

        emptyCategory = errorOf(layout.AddCustomRow("", BlankRow("A")));
        emptyTag = errorOf(layout.AddCustomRow("Rules", BlankRow("")));
        slashTag = errorOf(layout.AddCustomRow("Rules", BlankRow("A/B")));
        pathCategory = errorOf(layout.AddCustomRow("Rules|Sub", BlankRow("A")));
        InspectorCustomRow nameless = BlankRow("Nameless");
        nameless.name = Text();
        noName = errorOf(layout.AddCustomRow("Rules", Move(nameless)));
        InspectorCustomGroup namelessGroup;
        namelessGroup.tag = "NamelessGroup";
        noGroupName = errorOf(layout.AddCustomGroup("Rules", Move(namelessGroup)));
        InspectorCustomRow bare;
        bare.tag = "Bare";
        noFactory = errorOf(layout.AddCustomRow("Rules", Move(bare)));
        CHECK(layout.AddCustomRow("Rules", BlankRow("A")).IsOk());
        InspectorCustomRow again = BlankRow("A");
        duplicate = errorOf(layout.AddCustomRow("Rules", Move(again)));
        // 실패한 기록은 행을 옮기지 않는다.
        rowKeptOnFailure = again.makeValue.IsBound();
        InspectorCustomRow twins[] = {BlankRow("Same"), BlankRow("Same")};
        InspectorCustomGroup twinGroup;
        twinGroup.tag = "Twins";
        twinGroup.name = Text::FromValue("Twins");
        twinGroup.rows = Span<InspectorCustomRow>(twins, 2);
        groupDuplicateChild = errorOf(layout.AddCustomGroup("Rules", Move(twinGroup)));
        const StringView badOrder[] = {"Rules", ""};
        emptySortName = errorOf(layout.SortCategories(badOrder));

        // 행 상한(묶음 자식 포함)과 묶음 상한이다. 태그는 번호 글자다.
        char tags[editor::InspectorMaxCustomRows + 1][8] = {};
        usize lengths[editor::InspectorMaxCustomRows + 1] = {};
        for (usize index = 1; index <= editor::InspectorMaxCustomRows; ++index) {
            usize value = index;
            usize length = 0;
            char digits[8] = {};
            do {
                digits[length++] = static_cast<char>('0' + value % 10);
                value /= 10;
            } while (value != 0);

            for (usize at = 0; at < length; ++at) {
                tags[index][at] = digits[length - 1 - at];
            }

            lengths[index] = length;

            const StringView tag(tags[index], length);
            if (auto added = layout.AddCustomRow("Rules", BlankRow(tag)); !added) {
                rowOverflow = added.Error();
                break;
            }
        }

        for (usize index = 0; index <= editor::InspectorMaxCustomGroups; ++index) {
            InspectorCustomGroup group;
            group.tag = StringView(tags[index + 1], lengths[index + 1]);
            group.name = Text::FromValue("Group");
            if (auto added = layout.AddCustomGroup("Groups", Move(group)); !added) {
                groupOverflow = added.Error();
                break;
            }
        }

        recorded = layout.Customs().Size();
        // 이 배치는 실패한다 — 기록은 모두 버려진다.
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
};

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

// 되돌리기·복사 가능 시험의 배치다(UE FResetToDefaultOverride·CanCopy 자리).
struct ResetState {
    uint32 resets = 0;
    uint32 copies = 0;
    bool resetShown = true;
    bool rowEnabled = true;
    bool copyAllowed = false;
    // delegate가 도는 동안 표를 다시 짓는 원본이다(null이면 하지 않는다).
    InspectorSource* rebuildDuringCall = nullptr;

    void RebuildNow() noexcept {
        if (rebuildDuringCall != nullptr) {
            CHECK(rebuildDuringCall->Rebuild().IsOk());
        }
    }

    void Reset() noexcept {
        RebuildNow();
        ++resets;
    }

    bool ResetShown() noexcept {
        return resetShown;
    }

    bool Enabled() noexcept {
        return rowEnabled;
    }

    void Copy() noexcept {
        RebuildNow();
        ++copies;
    }

    bool CanCopy() noexcept {
        return copyAllowed;
    }

    // Slot은 되돌리기·복사 가능 delegate가 있고, Plain은 되돌리기가 없다.
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept {
        InspectorCustomRow slot = BlankRow("Slot");
        slot.enabled = Delegate<bool()>::CreateRaw(this, &ResetState::Enabled);
        slot.copy = Delegate<void()>::CreateRaw(this, &ResetState::Copy);
        slot.canCopy = Delegate<bool()>::CreateRaw(this, &ResetState::CanCopy);
        slot.reset = Delegate<void()>::CreateRaw(this, &ResetState::Reset);
        slot.resetVisible = Delegate<bool()>::CreateRaw(this, &ResetState::ResetShown);
        if (auto added = layout.AddCustomRow("LOD0", Move(slot)); !added) {
            return added;
        }

        InspectorCustomRow plain = BlankRow("Plain");
        plain.copy = Delegate<void()>::CreateRaw(this, &ResetState::Copy);
        return layout.AddCustomRow("LOD0", Move(plain));
    }
};

// 범주 머리·행 메뉴 항목·묶음 머리 복사 시험의 배치다(29장 ST6d6).
struct MenuState {
    uint32 oldHeaders = 0;
    uint32 newHeaders = 0;
    uint32 orphanHeaders = 0;
    uint32 firsts = 0;
    uint32 seconds = 0;
    uint32 copies = 0;
    uint32 pastes = 0;
    bool rowEnabled = true;
    bool secondEnabled = false;
    bool groupAllowed = false;
    // 머리 공장이 도는 동안 다시 짓는 원본이다(공장 수명 시험 — null이면 하지 않는다).
    InspectorSource* rebuildInHeader = nullptr;
    // 묶음 머리 delegate가 도는 동안 표를 다시 짓는 원본이다(null이면 하지 않는다).
    InspectorSource* rebuildInGroup = nullptr;
    // 있으면 둘째 항목의 활성을 물을 때마다 다시 짓는다.
    InspectorSource* rebuildInEnabled = nullptr;
    uint32 customizes = 0;
    InspectorRefreshRequest refresh;
    ErrorCode emptyHeader = ErrorCode::None;
    ErrorCode emptyHeaderCategory = ErrorCode::None;
    ErrorCode emptyLabel = ErrorCode::None;
    ErrorCode emptyExecute = ErrorCode::None;
    ErrorCode tooMany = ErrorCode::None;
    ErrorCode groupChildEmptyLabel = ErrorCode::None;
    ErrorCode groupEmptyLabel = ErrorCode::None;
    bool itemsKeptOnFailure = false;

    Result<SharedPtr<ui::Element>> OldHeader(Allocator& allocator) noexcept {
        ++oldHeaders;
        return MakeBlank(allocator);
    }

    Result<SharedPtr<ui::Element>> NewHeader(Allocator& allocator) noexcept {
        if (rebuildInHeader != nullptr) {
            InspectorSource& source = *rebuildInHeader;
            rebuildInHeader = nullptr;
            CHECK(source.Rebuild().IsOk());
        }

        ++newHeaders;
        return MakeBlank(allocator);
    }

    Result<SharedPtr<ui::Element>> OrphanHeader(Allocator& allocator) noexcept {
        ++orphanHeaders;
        return MakeBlank(allocator);
    }

    void First() noexcept {
        ++firsts;
    }

    void Second() noexcept {
        ++seconds;
    }

    void Copy() noexcept {
        ++copies;
    }

    void Paste() noexcept {
        if (rebuildInGroup != nullptr) {
            CHECK(rebuildInGroup->Rebuild().IsOk());
        }

        ++pastes;
    }

    bool RowEnabled() noexcept {
        return rowEnabled;
    }

    bool SecondEnabled() noexcept {
        if (rebuildInEnabled != nullptr) {
            CHECK(rebuildInEnabled->Rebuild().IsOk());
        }

        return secondEnabled;
    }

    bool GroupAllowed() noexcept {
        if (rebuildInGroup != nullptr) {
            CHECK(rebuildInGroup->Rebuild().IsOk());
        }

        return groupAllowed;
    }

    InspectorRowMenuItem Item(StringView label) noexcept {
        return InspectorRowMenuItem{.label = Text::FromValue(label),
                                    .execute =
                                        Delegate<void()>::CreateRaw(this, &MenuState::First)};
    }

    void CheckRules(InspectorLayoutBuilder& layout) noexcept {
        auto errorOf = [](Result<void> result) noexcept {
            return result ? ErrorCode::None : result.Error();
        };

        const usize recorded = layout.Customs().Size();
        emptyHeader = errorOf(layout.SetCategoryHeader("LOD0", InspectorRowFactory{}));
        emptyHeaderCategory = errorOf(layout.SetCategoryHeader(
            "", InspectorRowFactory::CreateRaw(this, &MenuState::OldHeader)));
        InspectorRowMenuItem nameless[] = {Item("Kept"), Item("X")};
        nameless[1].label = Text();
        InspectorCustomRow row = BlankRow("Broken");
        row.menuItems = nameless;
        emptyLabel = errorOf(layout.AddCustomRow("LOD0", Move(row)));
        // 실패하면 항목을 옮기지 않는다.
        itemsKeptOnFailure = nameless[0].execute.IsBound() && row.makeValue.IsBound();
        InspectorRowMenuItem idle[] = {InspectorRowMenuItem{.label = Text::FromValue("Idle")}};
        row.menuItems = idle;
        emptyExecute = errorOf(layout.AddCustomRow("LOD0", Move(row)));
        InspectorRowMenuItem many[editor::InspectorMaxRowMenuItems + 1];
        for (InspectorRowMenuItem& item : many) {
            item = Item("Many");
        }

        row.menuItems = many;
        tooMany = errorOf(layout.AddCustomRow("LOD0", Move(row)));
        InspectorCustomRow children[] = {BlankRow("Child")};
        children[0].menuItems = nameless;
        InspectorCustomGroup group;
        group.tag = "BrokenGroup";
        group.name = Text::FromValue("BrokenGroup");
        group.rows = children;
        groupChildEmptyLabel = errorOf(layout.AddCustomGroup("LOD0", Move(group)));
        InspectorCustomGroup itemless;
        itemless.tag = "BrokenItems";
        itemless.name = Text::FromValue("BrokenItems");
        itemless.menuItems = nameless;
        groupEmptyLabel = errorOf(layout.AddCustomGroup("LOD0", Move(itemless)));
        CHECK(layout.Customs().Size() == recorded);
    }

    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept {
        ++customizes;
        refresh = layout.RefreshRequest();
        if (auto edited = layout.EditCategory("LOD0", InspectorCategoryPriority::Variable,
                                              Text::FromValue("LOD 0"));
            !edited) {
            return edited;
        }

        // 마지막 기록이 이긴다. Orphan 범주에는 행이 없다.
        auto header = layout.SetCategoryHeader(
            "LOD0", InspectorRowFactory::CreateRaw(this, &MenuState::OldHeader));
        if (header) {
            header = layout.SetCategoryHeader(
                "LOD0", InspectorRowFactory::CreateRaw(this, &MenuState::NewHeader));
        }

        if (header) {
            header = layout.SetCategoryHeader(
                "Orphan", InspectorRowFactory::CreateRaw(this, &MenuState::OrphanHeader));
        }

        if (!header) {
            return header;
        }

        InspectorRowMenuItem items[] = {Item("First Action"), Item("Second Action")};
        items[1].execute = Delegate<void()>::CreateRaw(this, &MenuState::Second);
        items[1].enabled = Delegate<bool()>::CreateRaw(this, &MenuState::SecondEnabled);
        InspectorCustomRow row = BlankRow("Menu");
        row.enabled = Delegate<bool()>::CreateRaw(this, &MenuState::RowEnabled);
        row.menuItems = items;
        if (auto added = layout.AddCustomRow("LOD0", Move(row)); !added) {
            return added;
        }

        InspectorRowMenuItem childItems[] = {Item("Child Action")};
        InspectorCustomRow children[] = {BlankRow("Section0")};
        children[0].menuItems = childItems;
        InspectorCustomGroup group;
        group.tag = "Sections";
        group.name = Text::FromValue("Sections");
        group.copy = Delegate<void()>::CreateRaw(this, &MenuState::Copy);
        group.canCopy = Delegate<bool()>::CreateRaw(this, &MenuState::GroupAllowed);
        group.paste = Delegate<void()>::CreateRaw(this, &MenuState::Paste);
        group.canPaste = Delegate<bool()>::CreateRaw(this, &MenuState::GroupAllowed);
        group.rows = children;
        InspectorRowMenuItem groupItems[] = {Item("Group Action")};
        group.menuItems = groupItems;
        if (auto added = layout.AddCustomGroup("LOD0", Move(group)); !added) {
            return added;
        }

        CheckRules(layout);
        return Result<void>::Success();
    }

    // 머리를 기록하고 실패한다(기록이 버려지는지 본다).
    Result<void> CustomizeAndFail(InspectorLayoutBuilder& layout) noexcept {
        CHECK(layout
                  .SetCategoryHeader("Rendering",
                                     InspectorRowFactory::CreateRaw(this, &MenuState::OldHeader))
                  .IsOk());
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
};

// 열린 메뉴에서 글자가 label인 줄이다(root 아래 전체).
ui::MenuRow* FindMenuRow(ui::Element& root, StringView label) noexcept {
    if (auto* row = ui::ElementCast<ui::MenuRow>(&root);
        row != nullptr && row->LabelText() == label) {
        return row;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (ui::MenuRow* found = FindMenuRow(*root.ChildAt(index), label)) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

// 인스턴스 배치는 같은 타입의 등록부 배치 대신 쓰이고, 조상 타입의 등록부 배치는 그대로 쓰인다(UE
// DetailLayoutHelpers — 인스턴스 배치가 먼저).
TEST(InspectorCustomRow_InstanceLayoutReplacesRegistry) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeChildComponent>();
    REQUIRE(!probe.IsNull());
    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(layouts
                .Register(GeneratedType<InspectorProbeComponent>::Id(), LayoutOwner,
                          &LayoutNamedRendering)
                .IsOk());
    REQUIRE(layouts
                .Register(GeneratedType<InspectorProbeChildComponent>::Id(), LayoutOwner,
                          &LayoutChildUncommon)
                .IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {probe};

    // 등록부만: Rendering은 맨 뒤(Uncommon)이고 이름은 조상 배치의 "Look"이다.
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(RootName(source, source.RootCount() - 1) == StringView("Look"));

    LayoutState state;
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorProbeChildComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&state, &LayoutState::CustomizeRenderingFirst)}};
    source.SetInstanceLayouts(instances);
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(state.customizeCalls == 1u);
    // 인스턴스 배치(Important)가 파생 등록부 배치(Uncommon) 대신이다 — Rendering이 맨 앞이다.
    CHECK(RootName(source, 0) == StringView("Look"));

    // 등록부 없이 인스턴스 배치만 있어도 부른다.
    source.SetClassLayouts(nullptr);
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(state.customizeCalls == 2u);
    CHECK(RootName(source, 0) == StringView("Rendering"));
}

// 필드 없는 새 범주·범주 순서·범주 안 순서·묶음·persistId다.
TEST(InspectorCustomRow_CategoriesGroupsAndOrder) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    LayoutState state;
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&state, &LayoutState::Customize)}};
    InspectorSource source(fixture.allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    // SortCategories: Rendering, LOD0이 맨 앞이다(숨긴 Internal은 무시, 나머지는 지금 순서 —
    // Behavior가 다음). LOD0은 Default 우선순위라 정렬 없이는 필드 범주 뒤다.
    REQUIRE(source.RootCount() > 3u);
    CHECK(RootIndex(source, "Internal") == source.RootCount());
    CHECK(RootName(source, 0) == StringView("Rendering"));
    CHECK(RootName(source, 1) == StringView("LOD 0"));
    CHECK(RootName(source, 2) == StringView("Behavior"));
    // 표시 이름 없는 새 범주는 이름 그대로다(Warning).
    CHECK(RootIndex(source, "Bare") < source.RootCount());

    // LOD0: Counted·Toggled·Whole·Sections(묶음 — 자식 둘) 기록 순서다.
    const uint64 lod = source.RootKey(1);
    REQUIRE(source.ChildCount(lod) == 4u);
    const ui::PropertyGridItem counted = Describe(source, source.ChildKey(lod, 0));
    CHECK(counted.kind == ui::PropertyGridItemKind::Property);
    CHECK(counted.persistId == StringView("InspectorProbeComponent/LOD0/Counted"));
    CHECK(counted.filterText == StringView("Material Slot"));
    CHECK(counted.toolTip.text.SourcePattern() == StringView("Counted tip"));
    CHECK(Describe(source, source.ChildKey(lod, 1)).toolTip.text.SourcePattern().IsEmpty());
    CHECK(counted.enabled);
    CHECK(!counted.readOnly);
    const uint64 group = source.ChildKey(lod, 3);
    const ui::PropertyGridItem groupItem = Describe(source, group);
    CHECK(groupItem.kind == ui::PropertyGridItemKind::Group);
    CHECK(groupItem.displayName.text.SourcePattern() == StringView("Sections"));
    CHECK(groupItem.persistId == StringView("InspectorProbeComponent/LOD0/Sections"));
    REQUIRE(source.ChildCount(group) == 2u);
    CHECK(Describe(source, source.ChildKey(group, 1)).persistId ==
          StringView("InspectorProbeComponent/LOD0/Sections/Section1"));
    CHECK(source.FindKey("InspectorProbeComponent/LOD0/Sections/Section0") ==
          source.ChildKey(group, 0));
    // 묶음은 처음 펼침, initiallyCollapsed면 접힘이다(격자는 묶음에 기본 거짓을 준다 — 펼침 기억이
    // 없으면).
    CHECK(!source.InitialExpansion(groupItem, false, false));
    const uint64 materials = source.FindKey("InspectorProbeComponent/Bare/Materials");
    REQUIRE(materials != 0);
    CHECK(source.InitialExpansion(Describe(source, materials), false, false));
    CHECK(source.ChildCount(materials) == 1u);

    // Rendering: 사용자 정의 행이 필드 행보다 앞이다.
    const uint64 renderingKey = source.RootKey(0);
    REQUIRE(source.ChildCount(renderingKey) > 1u);
    CHECK(Describe(source, source.ChildKey(renderingKey, 0)).persistId ==
          StringView("InspectorProbeComponent/Rendering/Lead"));
    CHECK(Describe(source, source.ChildKey(renderingKey, 1)).persistId ==
          StringView("InspectorProbeComponent/Rendering/brightness"));
}

// 칸 공장은 묶기마다 불리고, 활성·복사·붙여넣기는 배치 delegate다. 보임이 바뀌면 다시 읽기가 구조
// 바뀜을 알린다.
TEST(InspectorCustomRow_FactoriesActionsAndVisibility) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    LayoutState state;
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&state, &LayoutState::Customize)}};
    InspectorSource source(fixture.allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 counted = source.FindKey("InspectorProbeComponent/LOD0/Counted");
    REQUIRE(counted != 0);
    const ui::PropertyGridItem item = Describe(source, counted);
    // 값 칸 공장(배치 — 등록부가 없어도 된다)과 기본 이름 칸(빈 결과)이다.
    auto first = source.MakeValueElement(item, fixture.allocator);
    auto second = source.MakeValueElement(item, fixture.allocator);
    REQUIRE(first.IsOk());
    REQUIRE(second.IsOk());
    CHECK(first.Value().Get() != second.Value().Get());
    CHECK(state.valueCalls == 2u);
    auto name = source.MakeNameElement(item, fixture.allocator);
    REQUIRE(name.IsOk());
    CHECK(!name.Value());
    auto noWhole = source.MakeWholeRowElement(item, fixture.allocator);
    REQUIRE(noWhole.IsOk());
    CHECK(!noWhole.Value());
    const uint64 whole = source.FindKey("InspectorProbeComponent/LOD0/Whole");
    REQUIRE(whole != 0);
    auto wholeElement = source.MakeWholeRowElement(Describe(source, whole), fixture.allocator);
    REQUIRE(wholeElement.IsOk());
    CHECK(wholeElement.Value());
    // 이름 뒤 요소는 준 행에만 있다. 묶음 머리는 툴팁을 보인다.
    auto extension = source.MakeNameExtension(item, fixture.allocator);
    REQUIRE(extension.IsOk());
    CHECK(extension.Value());
    auto noExtension = source.MakeNameExtension(Describe(source, whole), fixture.allocator);
    REQUIRE(noExtension.IsOk());
    CHECK(!noExtension.Value());
    const uint64 materials = source.FindKey("InspectorProbeComponent/Bare/Materials");
    REQUIRE(materials != 0);
    CHECK(Describe(source, materials).toolTip.text.SourcePattern() == "Materials tip");

    // 활성은 Describe마다 묻는다.
    state.rowEnabled = false;
    CHECK(!Describe(source, counted).enabled);
    state.rowEnabled = true;

    // 대상을 고치는 행은 고칠 수 없는 문서에서 꺼진다. 다른 행은 그대로다.
    CHECK(Describe(source, whole).enabled);
    editor::InspectorTargets readOnly = fixture.Targets(targets);
    readOnly.commands = nullptr;
    REQUIRE(source.SetTargets(readOnly).IsOk());
    CHECK(!Describe(source, source.FindKey("InspectorProbeComponent/LOD0/Whole")).enabled);
    CHECK(Describe(source, counted).enabled);
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    // 복사·붙여넣기(canPaste가 거짓이면 붙여넣지 않는다). 다른 사용자 정의 행은 동작이 없다.
    CHECK(source.CanCopy(counted));
    source.OnCopy(counted);
    CHECK(state.copies == 1u);
    CHECK(!source.CanPaste(counted));
    state.pasteAllowed = true;
    CHECK(source.CanPaste(counted));
    source.OnPaste(counted);
    CHECK(state.pastes == 1u);
    CHECK(!source.CanCopy(whole));
    CHECK(!source.CanPaste(whole));

    // 보임: 지을 때 보였고 delegate가 거짓이 되면 다시 읽기가 구조 바뀜이다 → 다시 짓기에서 빠진다.
    CHECK(source.FindKey("InspectorProbeComponent/LOD0/Toggled") != 0);
    source.ReadValues();
    CHECK(!source.StructureChanged());
    state.rowShown = false;
    source.ReadValues();
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.FindKey("InspectorProbeComponent/LOD0/Toggled") == 0);
    CHECK(source.FindKey("InspectorProbeComponent/LOD0/Counted") != 0);
}

// 되돌리기 화살표는 reset이 있고 resetVisible이 참일 때만 보이고(다시 짓지 않고 Describe마다
// 묻는다), 누르면 reset을 한 번 부른다. 숨었거나 행이 비활성이면 부르지 않는다. canCopy가 거짓이면
// 복사할 수 없다(Docs/Design/RocksStrata 29장 ST6d5).
TEST(InspectorCustomRow_ResetAndCanCopy) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    ResetState state;
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&state, &ResetState::Customize)}};
    InspectorSource source(fixture.allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 slot = source.FindKey("InspectorProbeComponent/LOD0/Slot");
    const uint64 plain = source.FindKey("InspectorProbeComponent/LOD0/Plain");
    REQUIRE(slot != 0);
    REQUIRE(plain != 0);

    // 복사 가능: canCopy가 거짓이면 복사하지 않고, 참이면 복사한다. canCopy가 없으면 copy만 본다.
    CHECK(!source.CanCopy(slot));
    source.OnCopy(slot);
    CHECK(state.copies == 0u);
    state.copyAllowed = true;
    CHECK(source.CanCopy(slot));
    source.OnCopy(slot);
    CHECK(state.copies == 1u);
    CHECK(source.CanCopy(plain));

    // 되돌리기 화살표: 보임은 Describe마다 묻는다(다시 짓기 없음).
    CHECK(Describe(source, slot).customResetVisible);
    state.resetShown = false;
    CHECK(!Describe(source, slot).customResetVisible);
    source.OnResetToDefault(slot);
    CHECK(state.resets == 0u);
    state.resetShown = true;
    CHECK(Describe(source, slot).customResetVisible);
    source.OnResetToDefault(slot);
    CHECK(state.resets == 1u);

    // 비활성 행은 화살표가 보여도 되돌리지 않는다(격자가 화살표를 끈다).
    state.rowEnabled = false;
    const ui::PropertyGridItem disabled = Describe(source, slot);
    CHECK(disabled.customResetVisible);
    CHECK(!disabled.enabled);
    source.OnResetToDefault(slot);
    CHECK(state.resets == 1u);
    state.rowEnabled = true;

    // reset이 없으면 화살표가 없다.
    CHECK(!Describe(source, plain).customResetVisible);
    source.OnResetToDefault(plain);
    CHECK(state.resets == 1u);

    // delegate가 도는 동안 표를 다시 지어도(붙여넣기가 줄 수를 바꾸는 경우) 실행 중인 기록은 그
    // 자리에 남고, 다음 호출은 새 기록을 쓴다.
    state.rebuildDuringCall = &source;
    source.OnResetToDefault(slot);
    source.OnCopy(slot);
    CHECK(state.resets == 2u && state.copies == 2u);
    CHECK(Describe(source, slot).customResetVisible);
    state.rebuildDuringCall = nullptr;
    source.OnResetToDefault(slot);
    CHECK(state.resets == 3u);
}

// 작성기 규칙: 빈 이름·공장 없음 InvalidArgument, 중복 AlreadyExists(실패하면 행을 옮기지 않는다),
// 행·묶음 상한 CapacityExceeded, 실패한 배치의 사용자 정의 기록은 버려진다.
TEST(InspectorCustomRow_BuilderRules) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    RuleResults rules;
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&rules, &RuleResults::Customize)}};
    InspectorSource source(fixture.allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(rules.emptyCategory == ErrorCode::InvalidArgument);
    CHECK(rules.emptyTag == ErrorCode::InvalidArgument);
    CHECK(rules.slashTag == ErrorCode::InvalidArgument);
    CHECK(rules.pathCategory == ErrorCode::InvalidArgument);
    CHECK(rules.noName == ErrorCode::InvalidArgument);
    CHECK(rules.noGroupName == ErrorCode::InvalidArgument);
    CHECK(rules.noFactory == ErrorCode::InvalidArgument);
    CHECK(rules.duplicate == ErrorCode::AlreadyExists);
    CHECK(rules.rowKeptOnFailure);
    CHECK(rules.groupDuplicateChild == ErrorCode::AlreadyExists);
    CHECK(rules.emptySortName == ErrorCode::InvalidArgument);
    CHECK(rules.rowOverflow == ErrorCode::CapacityExceeded);
    CHECK(rules.groupOverflow == ErrorCode::CapacityExceeded);
    CHECK(rules.recorded == editor::InspectorMaxCustomRows + editor::InspectorMaxCustomGroups);
    // 실패한 배치의 기록은 버려진다 — 사용자 정의 범주가 없다.
    CHECK(RootIndex(source, "Rules") == source.RootCount());
    CHECK(RootIndex(source, "Groups") == source.RootCount());
}

// 범주 머리 내용은 마지막 기록이고 행 없는 범주·머리 없는 범주는 없다. 공장이 도는 동안 다시 지어도
// 그 기록은 살아 있다. 실패한 배치의 머리는 버려진다. 메뉴 항목 인자 규칙도 본다(29장 ST6d6).
TEST(InspectorCustomRow_CategoryHeaderAndRules) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    MenuState state;
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&state, &MenuState::Customize)}};
    InspectorSource source(fixture.allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(state.emptyHeader == ErrorCode::InvalidArgument);
    CHECK(state.emptyHeaderCategory == ErrorCode::InvalidArgument);
    CHECK(state.emptyLabel == ErrorCode::InvalidArgument);
    CHECK(state.emptyExecute == ErrorCode::InvalidArgument);
    CHECK(state.groupChildEmptyLabel == ErrorCode::InvalidArgument);
    CHECK(state.groupEmptyLabel == ErrorCode::InvalidArgument);
    CHECK(state.tooMany == ErrorCode::CapacityExceeded);
    CHECK(state.itemsKeptOnFailure);

    const uint32 lod = RootIndex(source, "LOD 0");
    REQUIRE(lod < source.RootCount());
    CHECK(RootIndex(source, "Orphan") == source.RootCount());
    auto header =
        source.MakeCategoryHeader(Describe(source, source.RootKey(lod)), fixture.allocator);
    REQUIRE(header.IsOk());
    CHECK(header.Value() && state.newHeaders == 1u && state.oldHeaders == 0u);
    const uint32 rendering = RootIndex(source, "Rendering");
    REQUIRE(rendering < source.RootCount());
    auto none =
        source.MakeCategoryHeader(Describe(source, source.RootKey(rendering)), fixture.allocator);
    REQUIRE(none.IsOk());
    CHECK(!none.Value());

    state.rebuildInHeader = &source;
    auto rebuilt =
        source.MakeCategoryHeader(Describe(source, source.RootKey(lod)), fixture.allocator);
    REQUIRE(rebuilt.IsOk());
    CHECK(rebuilt.Value() && state.newHeaders == 2u && state.orphanHeaders == 0u);

    const InspectorInstanceLayout failing[] = {
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&state, &MenuState::CustomizeAndFail)}};
    source.SetInstanceLayouts(failing);
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint32 kept = RootIndex(source, "Rendering");
    REQUIRE(kept < source.RootCount());
    auto dropped =
        source.MakeCategoryHeader(Describe(source, source.RootKey(kept)), fixture.allocator);
    REQUIRE(dropped.IsOk());
    CHECK(!dropped.Value() && state.oldHeaders == 0u);
}

// 묶음 머리 복사·붙여넣기는 배치 delegate다(Shift 누름도 같은 원본 함수를 쓴다 — 29장 ST6d6).
TEST(InspectorCustomRow_GroupCopyPaste) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    MenuState state;
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&state, &MenuState::Customize)}};
    InspectorSource source(fixture.allocator);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 group = source.FindKey("InspectorProbeComponent/LOD0/Sections");
    REQUIRE(group != 0);
    CHECK(!source.CanCopy(group) && !source.CanPaste(group));
    source.OnCopy(group);
    source.OnPaste(group);
    CHECK(state.copies == 0u && state.pastes == 0u);
    state.groupAllowed = true;
    CHECK(source.CanCopy(group) && source.CanPaste(group));
    source.OnCopy(group);
    source.OnPaste(group);
    CHECK(state.copies == 1u && state.pastes == 1u);

    // 도는 동안 표를 다시 지어도 끝까지 실행한다(섹션 붙여넣기가 LOD 줄 구성을 바꾸는 경우).
    state.rebuildInGroup = &source;
    source.OnPaste(group);
    CHECK(state.pastes == 2u);
    state.rebuildInGroup = nullptr;
    CHECK(source.FindKey("InspectorProbeComponent/LOD0/Sections") == group);
    source.OnPaste(group);
    CHECK(state.pastes == 3u);
}

// 행 메뉴 항목은 기록 순서로 Edit 묶음 끝에 오고, 항목 enabled와 행 활성이 켜짐을 정하며, 누르면
// 실행한다. 다른 행 메뉴에는 없다(29장 ST6d6).
TEST(InspectorCustomRow_RowMenuItems) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    Editors editors(fixture);
    REQUIRE(editors.ready);
    MenuState state;
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&state, &MenuState::Customize)}};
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
    auto frame = [&]() noexcept {
        app.BeginFrame();
        return app.PrepareLayout(ui::Geometry::Root(MenuTestView, {}), 1).IsOk();
    };

    REQUIRE(frame());
    CHECK(state.newHeaders > 0u && state.oldHeaders == 0u);
    REQUIRE(view.Grid() != nullptr);
    ui::PropertyGrid& grid = *view.Grid();
    const uint64 row = view.FindField("InspectorProbeComponent/LOD0/Menu").Key();
    const uint64 child = view.FindField("InspectorProbeComponent/LOD0/Sections/Section0").Key();
    REQUIRE(grid.OpenRowMenu(row).IsOk());
    REQUIRE(frame());
    ui::MenuRow* last = FindMenuRow(*overlay.Value(), "Copy Internal Name");
    ui::MenuRow* first = FindMenuRow(*overlay.Value(), "First Action");
    ui::MenuRow* second = FindMenuRow(*overlay.Value(), "Second Action");
    REQUIRE(last != nullptr);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    const auto top = [](const ui::Element& element) noexcept {
        return element.GetGeometry().render.Apply({0, 0}).y;
    };
    CHECK(top(*last) < top(*first));
    CHECK(top(*first) < top(*second));
    CHECK(first->IsEnabled());
    CHECK(!second->IsEnabled());
    first->Invoke();
    CHECK(state.firsts == 1u);

    state.secondEnabled = true;
    REQUIRE(grid.OpenRowMenu(row).IsOk());
    REQUIRE(frame());
    second = FindMenuRow(*overlay.Value(), "Second Action");
    REQUIRE(second != nullptr);
    CHECK(second->IsEnabled());
    second->Invoke();
    CHECK(state.seconds == 1u);

    // 메뉴가 열린 채 표를 다시 지으면 같은 행의 같은 번호 항목을 실행한다.
    REQUIRE(grid.OpenRowMenu(row).IsOk());
    REQUIRE(frame());
    first = FindMenuRow(*overlay.Value(), "First Action");
    REQUIRE(first != nullptr);
    const uint32 customizes = state.customizes;
    REQUIRE(view.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(state.customizes == customizes + 1);
    REQUIRE(FindMenuRow(*overlay.Value(), "First Action") == first);
    first->Invoke();
    CHECK(state.firsts == 2u);

    // 누를 때 활성을 묻는 동안 표를 다시 지으면 새 기록의 항목을 실행한다.
    REQUIRE(grid.OpenRowMenu(row).IsOk());
    REQUIRE(frame());
    second = FindMenuRow(*overlay.Value(), "Second Action");
    REQUIRE(second != nullptr);
    const uint32 rebuilt = state.customizes;
    state.rebuildInEnabled = static_cast<InspectorSource*>(&grid.Source());
    second->Invoke();
    state.rebuildInEnabled = nullptr;
    CHECK(state.customizes > rebuilt);
    CHECK(state.seconds == 2u);

    // 메뉴를 연 뒤 꺼진 항목은 누를 때 다시 물어 실행하지 않는다(Warning).
    REQUIRE(grid.OpenRowMenu(row).IsOk());
    REQUIRE(frame());
    second = FindMenuRow(*overlay.Value(), "Second Action");
    REQUIRE(second != nullptr);
    CHECK(second->IsEnabled());
    state.secondEnabled = false;
    second->Invoke();
    CHECK(state.seconds == 2u);

    // 행이 꺼지면 항목도 꺼진다.
    state.rowEnabled = false;
    REQUIRE(grid.OpenRowMenu(row).IsOk());
    REQUIRE(frame());
    first = FindMenuRow(*overlay.Value(), "First Action");
    REQUIRE(first != nullptr);
    CHECK(!first->IsEnabled());

    // 묶음 자식 행도 자기 항목을 가진다.
    REQUIRE(grid.OpenRowMenu(child).IsOk());
    REQUIRE(frame());
    CHECK(FindMenuRow(*overlay.Value(), "Child Action") != nullptr);
    CHECK(FindMenuRow(*overlay.Value(), "First Action") == nullptr);

    // 묶음 머리 행도 자기 항목을 가진다(29장 ST6d12).
    const uint64 group = view.FindField("InspectorProbeComponent/LOD0/Sections").Key();
    REQUIRE(grid.OpenRowMenu(group).IsOk());
    REQUIRE(frame());
    ui::MenuRow* groupAction = FindMenuRow(*overlay.Value(), "Group Action");
    REQUIRE(groupAction != nullptr);
    CHECK(groupAction->IsEnabled());
    const uint32 before = state.firsts;
    groupAction->Invoke();
    CHECK(state.firsts == before + 1);
    app.Shutdown();
}

// 보기: 다시 짓기 요청이 다시 customize를 부르고(화면 트리 밖이면 바로), 보기가 사라지면 요청은
// 아무 일도 하지 않는다. 같은 타입 인스턴스 배치 둘은 InvalidArgument다.
TEST(InspectorCustomRow_ViewRefreshRequest) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    Editors editors(fixture);
    REQUIRE(editors.ready);
    LayoutState state;
    const InspectorInstanceLayout twice[] = {
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&state, &LayoutState::Customize)},
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateRaw(&state, &LayoutState::Customize)}};
    {
        auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                      editors.shaper, ui::Platform{});
        REQUIRE(made.IsOk());
        CHECK(made.Value()
                  ->Initialize({.editors = &editors.registry, .instanceLayouts = twice})
                  .Error() == ErrorCode::InvalidArgument);
    }

    {
        auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                      editors.shaper, ui::Platform{});
        REQUIRE(made.IsOk());
        InspectorView& view = *made.Value();
        REQUIRE(view.Initialize({.editors = &editors.registry,
                                 .instanceLayouts = Span<const InspectorInstanceLayout>(twice, 1)})
                    .IsOk());
        const ObjectHandle one[] = {probe};
        REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
        CHECK(state.customizeCalls == 1u);
        CHECK(state.refresh.IsLive());
        state.refresh.Request();
        // 화면 트리 밖이라 바로 다시 읽고 다시 짓는다(배치를 다시 부른다).
        CHECK(state.customizeCalls == 2u);
        CHECK(view.FindField("InspectorProbeComponent/Behavior/speed").IsValid());
    }

    // 보기가 사라졌다 — 요청은 아무 일도 하지 않는다.
    CHECK(!state.refresh.IsLive());
    state.refresh.Request();
    CHECK(state.customizeCalls == 2u);
}

// 필드 행 뒤의 줄, 처음에 접힌 범주, 흐린 이름과 이름 아래 글(ST6d13). 펼침 기억은 처음 접힘보다
// 앞선다.
TEST(InspectorCustomRow_TrailingRowsAndNames) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    const InspectorInstanceLayout instances[] = {
        {.type = GeneratedType<InspectorProbeComponent>::Id(),
         .customize = CustomizeDelegate::CreateLambda([](InspectorLayoutBuilder& layout) noexcept {
             InspectorCustomRow trailing = BlankRow("Trail");
             trailing.afterFields = true;
             trailing.subdued = true;
             trailing.nameNote = Text::FromValue("R: Roughness");
             trailing.nameWarning = Text::FromValue("Turn off sRGB");
             trailing.nameWarningIsError = true;
             Result<void> built = layout.AddCustomRow("Rendering", Move(trailing));
             if (built) {
                 InspectorCustomRow children[] = {BlankRow("Inner")};
                 InspectorCustomGroup group;
                 group.tag = "Last";
                 group.name = Text::FromValue("Last");
                 group.rows = children;
                 group.afterFields = true;
                 built = layout.AddCustomGroup("Rendering", Move(group));
             }

             if (built) {
                 built = layout.AddCustomRow("Rendering", BlankRow("Lead"));
             }

             // 자리는 맨 위 묶음이 정한다.
             InspectorCustomRow child = BlankRow("Child");
             child.afterFields = true;
             InspectorCustomRow wrongRows[] = {Move(child)};
             InspectorCustomGroup wrong;
             wrong.tag = "Wrong";
             wrong.name = Text::FromValue("Wrong");
             wrong.rows = wrongRows;
             CHECK(layout.AddCustomGroup("Rendering", Move(wrong)).Error() ==
                   ErrorCode::InvalidArgument);
             InspectorCustomGroup nested;
             nested.tag = "Nested";
             nested.parent = "Last";
             nested.name = Text::FromValue("Nested");
             nested.afterFields = true;
             CHECK(layout.AddCustomGroup("Rendering", Move(nested)).Error() ==
                   ErrorCode::InvalidArgument);
             CHECK(layout.SetInitiallyCollapsed("").Error() == ErrorCode::InvalidArgument);
             if (built) {
                 built = layout.SetInitiallyCollapsed("Rendering");
             }

             return built;
         })}};
    editor::InspectorViewState state(fixture.allocator);
    InspectorSource source(fixture.allocator);
    source.SetViewState(&state);
    source.SetInstanceLayouts(instances);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 rendering = source.FindKey("InspectorProbeComponent/Rendering");
    REQUIRE(rendering != 0);
    const usize count = source.ChildCount(rendering);
    REQUIRE(count > 3u);
    CHECK(Describe(source, source.ChildKey(rendering, 0)).persistId ==
          StringView("InspectorProbeComponent/Rendering/Lead"));
    const ui::PropertyGridItem field = Describe(source, source.ChildKey(rendering, 1));
    CHECK(field.persistId == StringView("InspectorProbeComponent/Rendering/brightness"));
    CHECK(!field.subduedName);
    CHECK(!field.nameNote.text.IsValid());
    CHECK(!field.nameWarning.text.IsValid() && !field.nameWarningIsError);
    const ui::PropertyGridItem trail = Describe(source, source.ChildKey(rendering, count - 2));
    CHECK(trail.persistId == StringView("InspectorProbeComponent/Rendering/Trail"));
    CHECK(trail.subduedName);
    CHECK(trail.nameNote.text.SourcePattern() == StringView("R: Roughness"));
    CHECK(trail.nameWarning.text.SourcePattern() == StringView("Turn off sRGB"));
    CHECK(trail.nameWarningIsError);
    const uint64 last = source.ChildKey(rendering, count - 1);
    CHECK(Describe(source, last).persistId == StringView("InspectorProbeComponent/Rendering/Last"));
    CHECK(source.ChildCount(last) == 1u);

    const ui::PropertyGridItem category = Describe(source, rendering);
    CHECK(!source.InitialExpansion(category, false, true));
    const uint64 other = source.FindKey("InspectorProbeComponent/Behavior");
    REQUIRE(other != 0);
    CHECK(source.InitialExpansion(Describe(source, other), false, true));
    REQUIRE(state.SetExpansion(category.persistId, true).IsOk());
    CHECK(source.InitialExpansion(category, false, true));
}

} // namespace inspector_custom_row_tests_file

#endif
