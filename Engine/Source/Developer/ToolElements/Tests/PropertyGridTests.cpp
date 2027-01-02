#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <ToolElements/Private/PropertyGrid/PropertyGridPropertyRow.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridRowIndent.h>
#include <UiCore/DragEvent.h>
#include <UiCore/ManualClock.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiFramework/Tests/TextContextTestSupport.h>

// 디테일 격자 시험이다(Docs/Design/UiToolkit 35장 UW4d3): 원본 검사(0·중복·고급 bit·종류 자리 —
// 실패하면 격자를 비움), 처음 펼침(저장값·고급만 가진 범주 접힘), 고급 펼침 행(마우스·키보드),
// 검색(낱말 AND·묶음 이름·조상 펼침·검색 뒤 펼침 복원·검색 테두리·범주 이름 보기 설정), 수정된
// 것만 보기, 빈 결과 문구, 측정 행 높이(구분선 포함), 배열 머리·원소(더하기·비우기·원소 메뉴·읽기
// 전용), 강조 이동, 복사·붙여넣기 단축(읽기 전용·비활성·CanPaste·범주 행·맥박), 행 메뉴 항목·
// 클립보드·커서 자리, 펼침 저장 알림(누름·키보드·모두 펼치기/접기, 검색 중 없음), 편집 조건·
// 되돌리기 단추, 공유 열 비율(끌기를 놓을 때만 저장 알림), Rocks 키보드 이동, 스크롤 막대, 반납 행
// 초점, 이름·한 행 공장.

namespace rocks::ui {

namespace {

constexpr Vec2 PropertyGridTestWindow{420, 600};
constexpr Vec2 PropertyGridShortWindow{420, 120};
// 이름 칸이 여덟 글자 이름보다 좁아지는 창 폭이다.
constexpr float NarrowNameWindowWidth = 120.0f;
constexpr float GridGlyphAdvance = 7.0f;
constexpr float GridValueHeight = 18.0f;
// 견본 값 부품의 원하는 폭이다.
constexpr float GridValueContentWidth = 40.0f;
// 값 칸 폭 시험의 넓은 창·좁은 창이다(값 열이 600 넘게·125보다 좁게).
constexpr Vec2 PropertyGridWideWindow{1200, 600};
constexpr Vec2 PropertyGridNarrowWindow{200, 600};
// 값 칸 폭 시험의 값 부품 폭이다(글자 폭 범위 안·밖).
constexpr float GridMediumContentWidth = 300.0f;
constexpr float GridWideContentWidth = 700.0f;
constexpr float GridTallValueHeight = 60.0f;
constexpr double GridPastPulse = 0.6;
// 분할선 끌기 거리(왼쪽 — 값 열이 넓어진다)다.
constexpr float GridSplitterDrag = -40.0f;

// 키다(범주 1–4, 속성은 범주 × 10 + 번호, 배열 원소는 머리 × 10 + 번호, 묶음 자식은 묶음 × 10 +
// 번호).
constexpr uint64 TransformKey = 1;
constexpr uint64 RenderingKey = 2;
constexpr uint64 PhysicsKey = 3;
constexpr uint64 LightingKey = 4;
constexpr uint64 StrayCategoryKey = 5;
constexpr uint64 LocationKey = 10;
constexpr uint64 RotationKey = 11;
constexpr uint64 MobilityKey = 12;
constexpr uint64 NotesKey = 13;
constexpr uint64 VisibleKey = 20;
constexpr uint64 TagsKey = 21;
constexpr uint64 CastShadowKey = 22;
constexpr uint64 FirstTagKey = 210;
constexpr uint64 SecondTagKey = 211;
constexpr uint64 ThirdTagKey = 212;
constexpr uint64 MassKey = 30;
constexpr uint64 ShadowsGroupKey = 40;
constexpr uint64 BiasKey = 400;
constexpr uint64 SoftnessKey = 401;

// 시험 클립보드다(Platform 함수 포인터가 쓴다).
char gridClipboard[64]{};
usize gridClipboardLength = 0;

Result<void> WriteGridClipboard(StringView text) noexcept {
    if (text.ByteCount() > sizeof(gridClipboard)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize i = 0; i < text.ByteCount(); ++i) {
        gridClipboard[i] = text.Data()[i];
    }

    gridClipboardLength = text.ByteCount();
    return Result<void>::Success();
}

StringView GridClipboard() noexcept {
    return StringView(gridClipboard, gridClipboardLength);
}

// 끌기를 세는 범주 머리 내용이다.
class GridDropFrame final : public Frame {
public:
    using Frame::Frame;

    DragOverReply OnDragOver(const DragEvent&) noexcept override {
        ++overs;
        return DragOverReply::Accept;
    }

    void OnDragLeave(const DragEvent&) noexcept override {
        ++leaves;
    }

    bool OnDrop(const DragEvent&) noexcept override {
        ++drops;
        return true;
    }

    uint32 overs = 0;
    uint32 leaves = 0;
    uint32 drops = 0;
};

// 코드 포인트마다 폭 7인 클러스터 하나다(굵기·크기는 무시 — 격자 이름 칸은 run 하나다).
class GridTestShaper final : public TextShaper {
public:
    explicit GridTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    // 메뉴 레이블은 메뉴 양식(굵기·자간)으로 묶인다 — 시험 셰이퍼는 크기만 쓰고 양식은 무시한다.
    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override {
        return Shape(label, Text::FromValue(resolved), style.size);
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        return ShapePlain(label, view.source, size);
    }

    Result<void> ShapeRuns(Allocator&, TextLabel& label, StringView plain,
                           Span<const TextShapeRun> runs,
                           const ParagraphShapeOptions&) noexcept override {
        return ShapePlain(label, plain, runs.IsEmpty() ? 11.0f : runs[0].font.size);
    }

private:
    Result<void> ShapePlain(TextLabel& label, StringView plain, float size) noexcept {
        // 코드 포인트마다 클러스터 하나다(이어지는 UTF-8 byte는 앞 클러스터에 붙인다 — "…").
        Array<text::TextCluster> clusters(allocator_);
        for (usize i = 0; i < plain.ByteCount(); ++i) {
            const bool continuation = (static_cast<uint8>(plain.Data()[i]) & 0xC0) == 0x80;
            if (continuation && !clusters.IsEmpty()) {
                clusters[clusters.Size() - 1].byteEnd = i + 1;
                continue;
            }

            if (auto added = clusters.TryPushBack({.byteEnd = i + 1, .advance = GridGlyphAdvance});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size + 4, false);
    }

    Allocator& allocator_;
};

// 견본 원본이다: Transform(Location·Rotation 수정됨·Mobility 고급·Notes 높은 값 칸·편집 조건),
// Rendering(Visible 읽기 전용·Tags 배열 2개·CastShadow), Physics(고급 Mass만), Lighting(묶음
// Shadows — Bias·Softness).
class SampleSource final : public PropertyGridSource {
public:
    explicit SampleSource(Allocator& allocator) noexcept
        : allocator_(allocator), copies(allocator), pastes(allocator), resets(allocator),
          expansions(allocator), arrayActions(allocator), focusLeft(allocator),
          selectedSections(allocator) {
    }

    uint32 RootCount() const noexcept override {
        return 4;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        constexpr uint64 roots[] = {TransformKey, RenderingKey, PhysicsKey, LightingKey};
        return roots[index];
    }

    uint32 ChildCount(uint64 parent) const noexcept override {
        switch (parent) {
        case TransformKey:
            return 4;
        case RenderingKey:
            return 3;
        case PhysicsKey:
            return 1;
        case LightingKey:
            return emptyLighting ? 0 : 1;
        case ShadowsGroupKey:
            return 2;
        case TagsKey:
            return tagCount;
        default:
            return 0;
        }
    }

    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override {
        if (parent == TagsKey) {
            return FirstTagKey + index;
        }

        if (duplicate && parent == RenderingKey && index == 0) {
            return LocationKey;
        }

        if (parent == PhysicsKey) {
            if (badKey) {
                return MassKey | PropertyGridAdvancedKeyBit;
            }

            if (strayCategory) {
                return StrayCategoryKey;
            }

            if (strayElement) {
                return FirstTagKey;
            }
        }

        return parent * 10 + index;
    }

    bool Describe(uint64 key, PropertyGridItem& out) const noexcept override {
        const bool found = DescribeRow(key, out);
        if (found && warnsEveryRow) {
            out.nameWarning = PropertyGridText(Text::FromValue(warningText));
        }

        return found;
    }

    bool DescribeRow(uint64 key, PropertyGridItem& out) const noexcept {
        out = {};
        out.persistId = "Sample";
        // Tags 원소는 지금 원소 수 안의 키 전부다(원소 메뉴가 늘리고 줄인다).
        if (key >= FirstTagKey && key < FirstTagKey + tagCount) {
            out.kind = PropertyGridItemKind::ArrayElement;
            out.arrayIndex = static_cast<uint32>(key - FirstTagKey);
            out.displayName = Loc("Test.PropertyGrid.Tag", "Tag");
            out.readOnly = tagsReadOnly;
            out.fixedCount = tagsFixed;
            out.containerKind = tagsContainer;
            return true;
        }

        switch (key) {
        case TransformKey:
            out.kind = PropertyGridItemKind::Category;
            out.displayName = Loc("Test.PropertyGrid.Transform", "Transform");
            return true;
        case RenderingKey:
            out.kind = PropertyGridItemKind::Category;
            out.displayName = Loc("Test.PropertyGrid.Rendering", "Rendering");
            return true;
        case PhysicsKey:
            out.kind = PropertyGridItemKind::Category;
            out.displayName = Loc("Test.PropertyGrid.Physics", "Physics");
            return true;
        case LightingKey:
            out.kind = PropertyGridItemKind::Category;
            if (!unnamedRows) {
                out.displayName = Loc("Test.PropertyGrid.Lighting", "Lighting");
            }

            return true;
        case StrayCategoryKey:
            out.kind = PropertyGridItemKind::Category;
            out.displayName = Loc("Test.PropertyGrid.Stray", "Stray");
            return true;
        case ShadowsGroupKey:
            out.kind = PropertyGridItemKind::Group;
            out.displayName = Loc("Test.PropertyGrid.Shadows", "Shadows");
            return true;
        case BiasKey:
            out.displayName = Loc("Test.PropertyGrid.Bias", "Bias");
            return true;
        case SoftnessKey:
            out.displayName = Loc("Test.PropertyGrid.Softness", "Softness");
            return true;
        case LocationKey:
            out.displayName = Loc("Test.PropertyGrid.Location", "Location");
            out.internalName = "RelativeLocation";
            out.toolTip =
                otherLocationHelp
                    ? Loc("Test.PropertyGrid.LocationOtherToolTip", "Where the light sits")
                    : Loc("Test.PropertyGrid.LocationToolTip", "Where the component sits");
            out.valueText = "0 0 0";
            out.valueWidth = locationWidth;
            return true;
        case RotationKey:
            out.displayName = Loc("Test.PropertyGrid.Rotation", "Rotation");
            out.valueText = "0 90 0";
            out.differsFromDefault = rotationDiffers;
            return true;
        case MobilityKey:
            out.displayName = Loc("Test.PropertyGrid.Mobility", "Mobility");
            out.advanced = true;
            return true;
        case NotesKey:
            if (!unnamedRows) {
                out.displayName = Loc("Test.PropertyGrid.Notes", "Notes");
            }

            out.editConditionToggle =
                notesMixed ? CheckState::Indeterminate : ToCheckState(notesEnabled);
            out.editConditionToolTip = &notesToggleToolTip;
            out.readOnly = notesReadOnly;
            out.editConditionWhenReadOnly = notesToggleWhenReadOnly;
            out.customResetVisible = notesResetVisible;
            return true;
        case VisibleKey:
            out.displayName = Loc("Test.PropertyGrid.Visible", "Visible");
            out.readOnly = true;
            return true;
        case TagsKey:
            out.kind = PropertyGridItemKind::ArrayHeader;
            out.containerKind = tagsContainer;
            out.arrayCount = tagCount;
            out.displayName = Loc("Test.PropertyGrid.Tags", "Tags");
            out.undetermined = tagsMixed;
            out.readOnly = tagsReadOnly;
            out.fixedCount = tagsFixed;
            out.valueWidth = tagsWidth;
            return true;
        case CastShadowKey:
            out.displayName = Loc("Test.PropertyGrid.CastShadow", "Cast Shadow");
            out.subduedName = notedRows;
            out.nameNote = notedRows ? PropertyGridText(Text::FromValue("R: Near\nG: Far"))
                                     : PropertyGridText();
            out.nameWarning =
                warnedRows ? PropertyGridText(Text::FromValue(warningText)) : PropertyGridText();
            out.nameWarningIsError = brokenRows;
            out.filterText = "shadow lighting";
            return true;
        case MassKey:
            out.displayName = Loc("Test.PropertyGrid.Mass", "Mass");
            out.advanced = true;
            return true;
        default:
            return false;
        }
    }

    Result<SharedPtr<Element>> MakeValueElement(const PropertyGridItem& item,
                                                Allocator& allocator) noexcept override {
        auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!frame) {
            return Result<SharedPtr<Element>>::Failure(frame.Error());
        }

        frame.Value()->SetDesiredSize(
            {item.key == LocationKey ? locationContentWidth : GridValueContentWidth,
             item.key == NotesKey ? GridTallValueHeight : GridValueHeight});
        if (item.key != NotesKey) {
            return Result<SharedPtr<Element>>::Success(frame.Value());
        }

        // Notes 값 칸은 초점을 받는 체크 상자를 담는다(Enter가 편집 조건 체크 상자보다 값 칸을
        // 먼저 고르는지 본다).
        auto check = SharedPtr<CheckBox>::TryMake(allocator, allocator);
        if (!check) {
            return Result<SharedPtr<Element>>::Failure(check.Error());
        }

        notesValueCheck = check.Value().Get();
        auto built = frame.Value()->Construct({.content = check.Value(),
                                               .desiredSize = Vec2{40, GridTallValueHeight},
                                               .horizontalAlignment = StackAlignment::Start,
                                               .verticalAlignment = StackAlignment::Start});
        return built ? Result<SharedPtr<Element>>::Success(frame.Value())
                     : Result<SharedPtr<Element>>::Failure(built.Error());
    }

    Result<SharedPtr<Element>> MakeNameElement(const PropertyGridItem& item,
                                               Allocator& allocator) noexcept override {
        // Cast Shadow에 글이나 경고를 다는 시험은 격자가 만든 이름을 본다.
        if (item.key != CastShadowKey || notedRows || warnedRows) {
            return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
        }

        auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!frame) {
            return Result<SharedPtr<Element>>::Failure(frame.Error());
        }

        frame.Value()->SetDesiredSize({30, GridValueHeight});
        customName = frame.Value().Get();
        return Result<SharedPtr<Element>>::Success(frame.Value());
    }

    Result<SharedPtr<Element>> MakeNameExtension(const PropertyGridItem& item,
                                                 Allocator& allocator) noexcept override {
        if (item.key != RotationKey) {
            return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
        }

        auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!frame) {
            return Result<SharedPtr<Element>>::Failure(frame.Error());
        }

        frame.Value()->SetDesiredSize({12, 12});
        nameExtension = frame.Value().Get();
        return Result<SharedPtr<Element>>::Success(frame.Value());
    }

    Result<SharedPtr<Element>> MakeCategoryHeader(const PropertyGridItem& item,
                                                  Allocator& allocator) noexcept override {
        if (item.key != headerCategory) {
            return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
        }

        auto frame = SharedPtr<GridDropFrame>::TryMake(allocator, allocator);
        if (!frame) {
            return Result<SharedPtr<Element>>::Failure(frame.Error());
        }

        frame.Value()->SetDesiredSize({GridValueContentWidth, GridValueHeight});
        categoryHeader = frame.Value().Get();
        return Result<SharedPtr<Element>>::Success(frame.Value());
    }

    Result<SharedPtr<Element>> MakeWholeRowElement(const PropertyGridItem& item,
                                                   Allocator& allocator) noexcept override {
        if (item.key != BiasKey) {
            return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
        }

        auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!frame) {
            return Result<SharedPtr<Element>>::Failure(frame.Error());
        }

        frame.Value()->SetDesiredSize({60, GridValueHeight});
        wholeRow = frame.Value().Get();
        return Result<SharedPtr<Element>>::Success(frame.Value());
    }

    void OnResetToDefault(uint64 key) noexcept override {
        Record(resets, key);
    }

    void OnArrayAdd(uint64) noexcept override {
        ++tagCount;
    }

    void OnArrayClear(uint64) noexcept override {
        tagCount = 0;
    }

    void OnArrayInsert(uint64 key) noexcept override {
        Record(arrayActions, key);
        ++tagCount;
    }

    void OnArrayDelete(uint64 key) noexcept override {
        Record(arrayActions, key);
        --tagCount;
    }

    void OnArrayDuplicate(uint64 key) noexcept override {
        Record(arrayActions, key);
        ++tagCount;
    }

    bool CanArrayDuplicate(uint64 key) const noexcept override {
        return key != SecondTagKey;
    }

    void OnEditConditionChanged(uint64, bool enabled) noexcept override {
        notesEnabled = enabled;
        notesMixed = false;
        ++editConditionChanges;
    }

    void OnCopy(uint64 key) noexcept override {
        Record(copies, key);
    }

    void OnPaste(uint64 key) noexcept override {
        Record(pastes, key);
    }

    void OnRowFocusLeft(uint64 key) noexcept override {
        Record(focusLeft, key);
    }

    bool CanCopy(uint64) const noexcept override {
        return true;
    }

    bool CanPaste(uint64 key) const noexcept override {
        return key != RotationKey;
    }

    void OnExpansionChanged(const PropertyGridItem& item, bool advanced,
                            bool expanded) noexcept override {
        if (!expansions.TryPushBack({item.key, advanced, expanded})) {
            ++lostRecords;
        }
    }

    bool InitialExpansion(const PropertyGridItem& item, bool advanced,
                          bool defaultExpanded) const noexcept override {
        // 저장값 흉내: Rendering 접힘, Transform 고급 펼침.
        if (restoreSaved && item.key == RenderingKey && !advanced) {
            return false;
        }

        if (restoreSaved && item.key == TransformKey && advanced) {
            return true;
        }

        return defaultExpanded;
    }

    // 펼침 알림에 key가 expanded로 있는지다.
    bool Notified(uint64 key, bool advanced, bool expanded) const noexcept {
        for (const Expansion& entry : expansions) {
            if (entry.key == key && entry.advanced == advanced && entry.expanded == expanded) {
                return true;
            }
        }

        return false;
    }

    struct Expansion {
        uint64 key = 0;
        bool advanced = false;
        bool expanded = false;
    };

    Allocator& allocator_;
    Array<uint64> copies;
    Array<uint64> pastes;
    Array<uint64> resets;
    Array<Expansion> expansions;
    Array<uint64> arrayActions;
    Array<uint64> focusLeft;
    // 기록하지 못한 콜백 수다(시험이 0인지 본다).
    uint32 lostRecords = 0;
    Element* notesValueCheck = nullptr;
    Element* customName = nullptr;
    Element* nameExtension = nullptr;
    // 머리 내용을 줄 범주(0이면 없음)와 만든 내용이다.
    uint64 headerCategory = 0;
    GridDropFrame* categoryHeader = nullptr;
    Element* wholeRow = nullptr;
    bool notesEnabled = false;
    // 여러 대상의 편집 조건 값이 갈린 섞임이다(35.12절).
    bool notesMixed = false;
    bool notesReadOnly = false;
    bool notesToggleWhenReadOnly = false;
    bool notesResetVisible = false;
    Text notesToggleToolTip{};
    bool rotationDiffers = true;
    bool tagsReadOnly = false;
    // 여러 대상의 원소 수가 갈린 섞임이다("Multiple Values").
    bool tagsMixed = false;
    // 고정 길이 배열이다(35.14 — 단추·원소 메뉴 없음).
    bool tagsFixed = false;
    PropertyGridContainerKind tagsContainer = PropertyGridContainerKind::Array;
    // Location 행의 값 칸 폭과 값 부품 원하는 폭이다(35.16절).
    Optional<PropertyGridValueWidth> locationWidth{};
    float locationContentWidth = GridValueContentWidth;
    // Tags 머리의 값 칸 폭이다(비우면 격자 기본 170 — 35.17절 5).
    Optional<PropertyGridValueWidth> tagsWidth{};
    uint32 tagCount = 2;
    uint32 editConditionChanges = 0;
    bool duplicate = false;
    bool badKey = false;
    bool strayCategory = false;
    bool strayElement = false;
    bool restoreSaved = false;
    // Lighting 범주를 처음엔 비운다(나중에 자식이 생겨도 처음 펼침을 따르는지 본다).
    bool emptyLighting = false;

    // 구획이다: General은 Transform, Rendering은 Rendering과 Lighting 범주다.
    bool OffersSections() const noexcept override {
        return offersSections;
    }

    Result<void> ListSections(Array<PropertyGridSection>& out) noexcept override {
        auto added = out.TryPushBack({.id = "General", .name = Text::FromValue("General")});
        if (added && !hidesRenderingSection) {
            added = out.TryPushBack({.id = "Rendering", .name = Text::FromValue("Rendering")});
        }

        return added;
    }

    bool IsInSection(uint64 categoryKey, StringView section) const noexcept override {
        return section == "General" ? categoryKey == TransformKey
                                    : categoryKey == RenderingKey || categoryKey == LightingKey;
    }

    Result<void> SelectedSections(Array<String>& out) const noexcept override {
        for (const String& section : selectedSections) {
            String copy(allocator_);
            auto stored = copy.TryAssign(section.View());
            if (stored) {
                stored = out.TryPushBack(Move(copy));
            }

            if (!stored) {
                return stored;
            }
        }

        return Result<void>::Success();
    }

    void OnSectionsSelected(Span<const String> sections) noexcept override {
        ++sectionNotices;
        selectedSections.Clear();
        for (const String& section : sections) {
            String copy(allocator_);
            if (!copy.TryAssign(section.View()) || !selectedSections.TryPushBack(Move(copy))) {
                ++lostRecords;
            }
        }
    }

    bool offersSections = false;
    bool hidesRenderingSection = false;
    uint32 sectionNotices = 0;
    Array<String> selectedSections;
    // Notes 행과 Lighting 범주의 표시 이름을 비워 둔다(기본 PropertyGridText — 빈 이름 행).
    bool unnamedRows = false;
    // Location의 도움말을 다른 글로 바꾼다.
    bool otherLocationHelp = false;
    // Cast Shadow의 이름을 흐리게 하고 아래에 글을 단다.
    bool notedRows = false;
    // Cast Shadow에 경고(또는 오류)를 단다.
    bool warnedRows = false;
    bool brokenRows = false;
    // 모든 항목에 경고를 준다(이름 칸은 원본이 만든 것 그대로다).
    bool warnsEveryRow = false;
    StringView warningText = "Needs a light";

private:
    void Record(Array<uint64>& list, uint64 key) noexcept {
        if (!list.TryPushBack(key)) {
            ++lostRecords;
        }
    }
};

// 메뉴 줄을 글자로 찾는다(열린 팝업 층 포함 — root 아래 전체).
MenuRow* FindGridMenuRow(Element& root, StringView label) noexcept {
    if (auto* row = ElementCast<MenuRow>(&root); row && row->LabelText() == label) {
        return row;
    }

    for (usize i = 0; i < root.ChildCount(); ++i) {
        if (MenuRow* found = FindGridMenuRow(*root.ChildAt(i), label)) {
            return found;
        }
    }

    return nullptr;
}

// label의 클러스터 가운데 검색 강조 바탕을 가진 것이 있는지다.
bool GridLabelHighlighted(const TextLabel& label) noexcept {
    for (const LabelDecoration& mark : label.Decorations()) {
        if (mark.highlight) {
            return true;
        }
    }

    return false;
}

// root 아래에서 툴팁을 가진 첫 요소다.
Element* FindGridToolTipOwner(Element& root) noexcept {
    if (root.HasToolTip()) {
        return &root;
    }

    for (usize i = 0; i < root.ChildCount(); ++i) {
        if (Element* found = FindGridToolTipOwner(*root.ChildAt(i))) {
            return found;
        }
    }

    return nullptr;
}

// root 아래에서 글자가 text인 첫 레이블이다.
const TextLabel* FindGridLabel(Element& root, StringView text) noexcept {
    if (auto* label = ElementCast<TextLabel>(&root); label && label->GetText() == text) {
        return label;
    }

    for (usize i = 0; i < root.ChildCount(); ++i) {
        if (const TextLabel* found = FindGridLabel(*root.ChildAt(i), text)) {
            return found;
        }
    }

    return nullptr;
}

// 글이 text인 레이블 수다(자신과 자손).
usize CountGridLabels(Element& root, StringView text) noexcept {
    const auto* label = ElementCast<TextLabel>(&root);
    usize count = label && label->GetText() == text ? 1 : 0;
    for (usize i = 0; i < root.ChildCount(); ++i) {
        count += CountGridLabels(*root.ChildAt(i), text);
    }

    return count;
}

// 같은 부모에서 element 바로 앞에 있는 자식이다. 없으면 null이다.
const Element* FindElementBefore(Element& root, const Element& element) noexcept {
    for (usize i = 0; i < root.ChildCount(); ++i) {
        if (root.ChildAt(i) == &element) {
            return i == 0 ? nullptr : root.ChildAt(i - 1);
        }

        if (const Element* found = FindElementBefore(*root.ChildAt(i), element)) {
            return found;
        }
    }

    return nullptr;
}

struct GridBench {
    explicit GridBench(Allocator& allocator) noexcept
        : allocator(allocator), app(allocator), source(allocator) {
        app.SetClock(clock.Function());
    }

    Allocator& allocator;
    ManualClock clock;
    Application app;
    SampleSource source;
    SharedPtr<Overlay> root;
    SharedPtr<PropertyGrid> grid;
    Vec2 window = PropertyGridTestWindow;
    bool showFilterArea = true;
    SharedPtr<PropertyGridCustomFilter> customFilter;
    float ratio = -1;
    uint32 ratioNotices = 0;

    bool Make() noexcept {
        auto shaper = SharedPtr<GridTestShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return false;
        }

        auto made =
            SharedPtr<PropertyGrid>::TryMake(allocator, allocator, shaper.Value(),
                                             Platform{.writeClipboardText = &WriteGridClipboard});
        if (!made) {
            return false;
        }

        grid = made.Value();
        auto initialized =
            grid->Initialize({.source = &source,
                              .viewId = "Sample",
                              .customFilter = customFilter,
                              .onValueRatioChanged =
                                  Delegate<void(float)>::CreateLambda([this](float value) noexcept {
                                      ratio = value;
                                      ++ratioNotices;
                                  }),
                              .showFilterArea = showFilterArea});
        if (!initialized) {
            return false;
        }

        // 메뉴 팝업 층은 Overlay 위에 붙는다(창 루트와 같다).
        auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!overlay || !overlay.Value()->TryAddChild(grid)) {
            return false;
        }

        root = overlay.Value();
        app.SetRoot(root);
        Frame(0);
        return true;
    }

    void Frame(double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        (void)app.PrepareLayout(Geometry::Root(window, {}), 1);
    }

    Vec2 RowCenter(uint64 key) const noexcept {
        Element* row = grid->RowElement(key);
        if (!row) {
            return {-1, -1};
        }

        const Geometry& geometry = row->GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    void Route(PointerEventType type, Vec2 at, input::MouseButton button) noexcept {
        (void)app.RoutePointer({.type = type, .position = at, .button = button});
    }

    void Click(Vec2 at, input::MouseButton button = input::MouseButton::Left) noexcept {
        Route(PointerEventType::Down, at, button);
        Route(PointerEventType::Up, at, button);
    }

    void ClickElement(Element& element) noexcept {
        const Geometry& geometry = element.GetGeometry();
        Click(geometry.render.Apply(geometry.size * 0.5f));
    }

    void Hold(input::Key key, bool down) noexcept {
        (void)app.RouteKey(0,
                           down ? input::InputEvent::KeyDown(key) : input::InputEvent::KeyUp(key));
    }

    void Press(input::Key key) noexcept {
        Hold(key, true);
        Hold(key, false);
    }

    PropertyGridPropertyRow* PropertyRow(uint64 key) const noexcept {
        return ElementCast<PropertyGridPropertyRow>(grid->RowElement(key));
    }

    MenuRow* MenuEntry(StringView label) const noexcept {
        return FindGridMenuRow(*root, label);
    }
};

} // namespace

// 원본 검사: 원본 없음·두 번 Initialize·0 키·중복 키·고급 bit 키·루트 밖 범주·배열 머리 밖 원소.
// 실패한 Refresh는 격자를 비우고(다음 배치가 옛 키를 묶지 않는다) 성공한 Refresh가 되돌린다.
TEST(ToolElements_PropertyGridRejectsInvalidSources) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    auto shaper = SharedPtr<GridTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto empty = SharedPtr<PropertyGrid>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(empty);
    CHECK(empty.Value()->Initialize({}).Error() == ErrorCode::InvalidArgument);
    CHECK(empty.Value()->Refresh().Error() == ErrorCode::NotReady);

    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    CHECK(grid.Initialize({.source = &bench.source}).Error() == ErrorCode::AlreadyExists);
    bool* const flags[] = {&bench.source.duplicate, &bench.source.badKey,
                           &bench.source.strayCategory, &bench.source.strayElement};
    for (bool* flag : flags) {
        *flag = true;
        CHECK(grid.Refresh().Error() == ErrorCode::InvalidArgument);
        *flag = false;
        bench.Frame(0);
        CHECK(!grid.IsItemVisible(LocationKey) && !grid.RowElement(LocationKey));
    }

    REQUIRE(grid.Refresh());
    bench.Frame(0);
    CHECK(grid.IsItemVisible(LocationKey) && grid.RowElement(LocationKey));
    bench.app.Shutdown();
}

// 판독기의 펼침 부탁: 고급 행은 스스로, 범주 행은 트리가 한다. 늘 펼친 고급 행은 받지 않는다
// (Docs/Design/UiToolkit 53.14.3절).
TEST(ToolElements_PropertyGridRowsExpandForAccessibility) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    const auto perform = [&bench, &grid](uint64 key, AccessibleAction action) noexcept {
        Element* row = grid.RowElement(key);
        const SharedPtr<Element> held =
            row && row->Parent() ? row->Parent()->FindChild(row) : SharedPtr<Element>{};
        const bool done = bench.app.PerformAccessibleAction(held, action);
        bench.Frame(0);
        return done;
    };
    const uint64 advanced = TransformKey | PropertyGridAdvancedKeyBit;
    REQUIRE(!grid.IsAdvancedExpanded(TransformKey));
    CHECK(perform(advanced, AccessibleAction::Collapse) && !grid.IsAdvancedExpanded(TransformKey));
    CHECK(perform(advanced, AccessibleAction::Expand) && grid.IsAdvancedExpanded(TransformKey));
    CHECK(perform(advanced, AccessibleAction::Expand) && grid.IsAdvancedExpanded(TransformKey));
    CHECK(perform(advanced, AccessibleAction::Collapse) && !grid.IsAdvancedExpanded(TransformKey));
    CHECK(!perform(advanced, AccessibleAction::Toggle));
    CHECK(perform(TransformKey, AccessibleAction::Collapse) && !grid.IsExpanded(TransformKey));
    CHECK(perform(TransformKey, AccessibleAction::Expand) && grid.IsExpanded(TransformKey));
}

// 처음 펼침(범주 펼침·속성 접힘·고급만 가진 범주는 접힘이고 펼치면 고급 강제), 고급 펼침 행(접힘 →
// 펼침 알림), 배열 머리 펼침, 측정 행 높이(구분선 1 px 포함). 처음 펼침은 알리지 않는다.
TEST(ToolElements_PropertyGridShowsCategoriesAdvancedRowsAndArrays) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    CHECK(bench.source.expansions.IsEmpty());
    CHECK(grid.IsExpanded(TransformKey) && grid.IsExpanded(RenderingKey));
    CHECK(grid.IsItemVisible(LocationKey) && grid.IsItemVisible(RotationKey));
    CHECK(!grid.IsItemVisible(MobilityKey));
    CHECK(grid.IsItemVisible(TransformKey | PropertyGridAdvancedKeyBit));
    CHECK(!grid.IsExpanded(PhysicsKey) && grid.IsAdvancedForced(PhysicsKey));
    CHECK(!grid.IsItemVisible(MassKey) && !grid.IsItemVisible(FirstTagKey));
    REQUIRE(grid.SetExpanded(PhysicsKey, true));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(MassKey));
    CHECK(bench.source.Notified(PhysicsKey, false, true));
    // 고급 행 키는 일반 펼침 API로 들어오지 않는다.
    CHECK(grid.SetExpanded(TransformKey | PropertyGridAdvancedKeyBit, true).Error() ==
          ErrorCode::NotFound);
    CHECK(grid.SetAdvancedExpanded(TransformKey | PropertyGridAdvancedKeyBit, true).Error() ==
          ErrorCode::NotFound);

    // 고급 행의 화살표와 이름은 범주 행과 왼쪽이 같다.
    {
        const auto partLeft = [&](uint64 key, usize part) noexcept {
            const Element* row = grid.RowElement(key);
            const Element* stack =
                row != nullptr && row->ChildCount() != 0 ? row->ChildAt(0) : nullptr;
            return stack != nullptr && part < stack->ChildCount()
                       ? stack->ChildAt(part)->GetGeometry().render.Apply({}).x
                       : -1.0f;
        };
        constexpr usize ArrowPart = 0;
        constexpr usize NamePart = 1;
        const uint64 advanced = TransformKey | PropertyGridAdvancedKeyBit;
        CHECK(partLeft(TransformKey, ArrowPart) >= 0.0f);
        CHECK(partLeft(advanced, ArrowPart) == partLeft(TransformKey, ArrowPart));
        CHECK(partLeft(advanced, NamePart) == partLeft(TransformKey, NamePart));
    }

    // 고급 펼침 행을 누르면 고급 항목이 나오고 원본에 알린다.
    bench.source.expansions.Clear();
    bench.Click(bench.RowCenter(TransformKey | PropertyGridAdvancedKeyBit));
    bench.Frame(0);
    CHECK(grid.IsAdvancedExpanded(TransformKey) && grid.IsItemVisible(MobilityKey));
    REQUIRE(bench.source.expansions.Size() == 1);
    CHECK(bench.source.Notified(TransformKey, true, true));

    REQUIRE(grid.SetExpanded(TagsKey, true));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(FirstTagKey) && grid.IsItemVisible(SecondTagKey));
    // 더하기 단추는 원본을 부르고 바로 다시 읽는다(행은 다음 배치에서 다시 묶인다). 접힌 배열이면
    // 머리를 펼쳐 새 원소를 보인다(UE OnAddItem).
    REQUIRE(grid.SetExpanded(TagsKey, false));
    bench.Frame(0);
    REQUIRE(grid.ArrayAddButton(TagsKey));
    bench.ClickElement(*grid.ArrayAddButton(TagsKey));
    CHECK(bench.source.tagCount == 3 && grid.IsExpanded(TagsKey));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(ThirdTagKey));
    PropertyGridPropertyRow* tags = bench.PropertyRow(TagsKey);
    tags = bench.PropertyRow(TagsKey);
    REQUIRE(tags && tags->ArrayClearButton());
    bench.ClickElement(*tags->ArrayClearButton());
    bench.Frame(0);
    CHECK(bench.source.tagCount == 0 && !grid.IsItemVisible(FirstTagKey));
    CHECK(grid.SetExpanded(999, true).Error() == ErrorCode::NotFound);

    // 높은 값 칸 행은 측정 높이(내용 + 구분선)를 받는다.
    Element* notes = grid.RowElement(NotesKey);
    REQUIRE(notes);
    CHECK(notes->GetGeometry().size.y >= GridTallValueHeight + PropertyGridRowSeparator);
    Element* location = grid.RowElement(LocationKey);
    REQUIRE(location);
    CHECK(location->GetGeometry().size.y >= PropertyGridRowMinHeight &&
          location->GetGeometry().size.y < GridTallValueHeight);
    CHECK(bench.source.lostRecords == 0);
    bench.app.Shutdown();
}

// 원소 메뉴: Insert·Delete·Duplicate가 원본으로 가고(Duplicate는 CanArrayDuplicate), 읽기 전용
// 배열은 더하기·비우기·원소 메뉴가 꺼지고, 고정 길이 배열은 그것들이 없다. 원소 이름은 "Index" "["
// n "]"이고(Map은 원본 이름) Set·Map 원소 메뉴는 Delete만이다.
TEST(ToolElements_PropertyGridArrayElementMenuAndReadOnlyArrays) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.SetExpanded(TagsKey, true));
    bench.Frame(0);
    PropertyGridPropertyRow* second = bench.PropertyRow(SecondTagKey);
    REQUIRE(second && second->ElementMenu() && second->NameLabel());
    CHECK(second->NameLabel()->GetText() == PropertyGridIndexLabel.Source());
    REQUIRE(second->ElementMenu()->Open());
    bench.Frame(0);
    MenuRow* duplicate = bench.MenuEntry("Duplicate");
    REQUIRE(duplicate && bench.MenuEntry("Insert") && bench.MenuEntry("Delete"));
    CHECK(!duplicate->IsEnabled());
    MenuRow* insert = bench.MenuEntry("Insert");
    insert->Invoke();
    REQUIRE(bench.source.arrayActions.Size() == 1);
    CHECK(bench.source.arrayActions[0] == SecondTagKey && bench.source.tagCount == 3);
    bench.Frame(0);
    CHECK(grid.IsItemVisible(ThirdTagKey));

    PropertyGridPropertyRow* first = bench.PropertyRow(FirstTagKey);
    REQUIRE(first && first->ElementMenu());
    REQUIRE(first->ElementMenu()->Open());
    bench.Frame(0);
    REQUIRE(bench.MenuEntry("Duplicate") && bench.MenuEntry("Duplicate")->IsEnabled());
    bench.MenuEntry("Duplicate")->Invoke();
    bench.Frame(0);
    PropertyGridPropertyRow* third = bench.PropertyRow(ThirdTagKey);
    REQUIRE(third && third->ElementMenu());
    REQUIRE(third->ElementMenu()->Open());
    bench.Frame(0);
    REQUIRE(bench.MenuEntry("Delete"));
    bench.MenuEntry("Delete")->Invoke();
    bench.Frame(0);
    REQUIRE(bench.source.arrayActions.Size() == 3);
    CHECK(bench.source.arrayActions[1] == FirstTagKey &&
          bench.source.arrayActions[2] == ThirdTagKey);

    // 읽기 전용 배열은 구조를 바꾸는 단추가 모두 꺼진다.
    bench.source.tagsReadOnly = true;
    REQUIRE(grid.UpdateItemStates());
    PropertyGridPropertyRow* tags = bench.PropertyRow(TagsKey);
    first = bench.PropertyRow(FirstTagKey);
    REQUIRE(tags && tags->ArrayAddButton() && tags->ArrayClearButton());
    REQUIRE(first && first->ElementMenu());
    CHECK(!tags->ArrayAddButton()->IsEnabled() && !tags->ArrayClearButton()->IsEnabled());
    CHECK(!first->ElementMenu()->IsEnabled());

    // 고정 길이 배열은 원소 수 글자만이고 단추·원소 메뉴가 없다(35.14).
    bench.source.tagsReadOnly = false;
    bench.source.tagsFixed = true;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    tags = bench.PropertyRow(TagsKey);
    first = bench.PropertyRow(FirstTagKey);
    REQUIRE(tags && first);
    CHECK(!tags->ArrayAddButton() && !tags->ArrayClearButton());
    CHECK(!first->ElementMenu());

    // Map 원소 이름은 원본 이름(키)이고 Set·Map 원소 메뉴는 Delete만이다(35.15).
    bench.source.tagsFixed = false;
    bench.source.tagsContainer = PropertyGridContainerKind::Map;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    first = bench.PropertyRow(FirstTagKey);
    REQUIRE(first && first->ElementMenu() && first->NameLabel());
    CHECK(first->NameLabel()->GetText() == "Tag");
    REQUIRE(first->ElementMenu()->Open());
    bench.Frame(0);
    CHECK(bench.MenuEntry("Delete") && !bench.MenuEntry("Insert") && !bench.MenuEntry("Duplicate"));
    bench.MenuEntry("Delete")->Invoke();
    bench.Frame(0);
    bench.source.tagsContainer = PropertyGridContainerKind::Set;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    first = bench.PropertyRow(FirstTagKey);
    REQUIRE(first && first->ElementMenu() && first->NameLabel());
    CHECK(first->NameLabel()->GetText() == PropertyGridIndexLabel.Source());
    REQUIRE(first->ElementMenu()->Open());
    bench.Frame(0);
    CHECK(bench.MenuEntry("Delete") && !bench.MenuEntry("Insert") && !bench.MenuEntry("Duplicate"));
    CHECK(bench.source.lostRecords == 0);
    bench.app.Shutdown();
}

// 범주 행 누름·키보드 오른쪽은 펼침을 바꾸고 알린다(Shift는 자손까지 — 바뀐 키마다).
TEST(ToolElements_PropertyGridCategoryClickTogglesExpansion) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    bench.Click(bench.RowCenter(RenderingKey));
    bench.Frame(0);
    CHECK(!grid.IsExpanded(RenderingKey) && !grid.IsItemVisible(VisibleKey));
    REQUIRE(bench.source.expansions.Size() == 1);
    CHECK(bench.source.Notified(RenderingKey, false, false));

    bench.Hold(input::Key::LeftShift, true);
    bench.Click(bench.RowCenter(RenderingKey));
    bench.Hold(input::Key::LeftShift, false);
    bench.Frame(0);
    CHECK(grid.IsExpanded(RenderingKey) && grid.IsExpanded(TagsKey));
    CHECK(grid.IsItemVisible(FirstTagKey));
    CHECK(bench.source.Notified(RenderingKey, false, true) &&
          bench.source.Notified(TagsKey, false, true));

    // 속성 펼침(키보드 왼쪽 — 트리)도 같은 알림으로 온다.
    Element* tags = grid.RowElement(TagsKey);
    REQUIRE(tags);
    REQUIRE(bench.app.SetFocus(0, *tags, FocusCause::Navigation));
    bench.Press(input::Key::Left);
    bench.Frame(0);
    CHECK(!grid.IsExpanded(TagsKey) && bench.source.Notified(TagsKey, false, false));
    CHECK(bench.source.lostRecords == 0);
    bench.app.Shutdown();
}

// 두 번 누른 행의 키로 알린다(한 번은 아님, 고급 펼침 행은 아님). 빈 콜백으로 떼면 알리지 않는다.
TEST(ToolElements_PropertyGridItemDoubleClick) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    uint64 last = 0;
    uint32 count = 0;
    grid.SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda([&](uint64 key) noexcept {
        last = key;
        ++count;
    }));
    const auto doubleClick = [&](uint64 key) noexcept {
        const Vec2 at = bench.RowCenter(key);
        for (uint8 clicks = 1; clicks <= 2; ++clicks) {
            (void)bench.app.RoutePointer({.type = PointerEventType::Down,
                                          .position = at,
                                          .button = input::MouseButton::Left,
                                          .clickCount = clicks});
            bench.Route(PointerEventType::Up, at, input::MouseButton::Left);
        }
    };
    bench.Click(bench.RowCenter(VisibleKey));
    CHECK(count == 0);
    doubleClick(VisibleKey);
    CHECK(count == 1 && last == VisibleKey);

    doubleClick(TransformKey | PropertyGridAdvancedKeyBit);
    CHECK(count == 1);

    grid.SetOnItemDoubleClicked({});
    doubleClick(VisibleKey);
    CHECK(count == 1);
    bench.app.Shutdown();
}

// 범주 머리 내용은 화살표 뒤 폭을 이름과 반씩 나누고(UE FillWidth(1) 둘), 내용이 없는 범주는 이름이
// 전체를 쓴다. 내용 위를 눌러도 펼침이 바뀐다.
TEST(ToolElements_PropertyGridCategoryHeaderContent) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.source.headerCategory = RenderingKey;
    REQUIRE(bench.Make());
    Element* row = bench.grid->RowElement(RenderingKey);
    Element* plainRow = bench.grid->RowElement(TransformKey);
    REQUIRE(row && plainRow && bench.source.categoryHeader);
    const TextLabel* name = FindGridLabel(*row, "Rendering");
    const TextLabel* plainName = FindGridLabel(*plainRow, "Transform");
    REQUIRE(name && plainName);
    const Geometry& header = bench.source.categoryHeader->GetGeometry();
    CHECK(math::Abs(header.size.x - name->GetGeometry().size.x) < 1.0f);
    CHECK(math::Abs(header.size.x * 2.0f - plainName->GetGeometry().size.x) < 1.0f);
    CHECK(header.render.Apply({0, 0}).x >=
          name->GetGeometry().render.Apply(name->GetGeometry().size).x - 1.0f);

    REQUIRE(bench.grid->IsExpanded(RenderingKey));
    bench.ClickElement(*bench.source.categoryHeader);
    bench.Frame(0);
    CHECK(!bench.grid->IsExpanded(RenderingKey));
    bench.app.Shutdown();
}

// 끌기는 줄 어디에 놓아도 머리 내용이 받는다. 머리 내용이 없는 줄은 받지 않는다.
TEST(ToolElements_PropertyGridCategoryHeaderTakesDrops) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.source.headerCategory = RenderingKey;
    REQUIRE(bench.Make());
    Element* row = bench.grid->RowElement(RenderingKey);
    Element* plainRow = bench.grid->RowElement(TransformKey);
    REQUIRE(row && plainRow && bench.source.categoryHeader);
    const GridDropFrame& header = *bench.source.categoryHeader;
    const DragEvent event{};
    CHECK(row->OnDragOver(event) == DragOverReply::Accept && header.overs == 1);
    CHECK(row->OnDrop(event) && header.drops == 1);
    row->OnDragLeave(event);
    CHECK(header.leaves == 1);
    CHECK(plainRow->OnDragOver(event) == DragOverReply::Unhandled && !plainRow->OnDrop(event));
    CHECK(header.overs == 1 && header.drops == 1);
    bench.app.Shutdown();
}

// 처음 펼침은 원본 저장값(InitialExpansion)을 따르고 알리지 않는다.
TEST(ToolElements_PropertyGridInitialExpansionUsesSavedState) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.source.restoreSaved = true;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    CHECK(!grid.IsExpanded(RenderingKey) && grid.IsExpanded(TransformKey));
    CHECK(grid.IsAdvancedExpanded(TransformKey) && grid.IsItemVisible(MobilityKey));
    CHECK(!grid.IsExpanded(PhysicsKey));
    CHECK(bench.source.expansions.IsEmpty());
    // 이미 본 키는 다시 묻지 않는다(사용자가 바꾼 펼침이 Refresh에 남는다).
    REQUIRE(grid.SetExpanded(RenderingKey, true));
    REQUIRE(grid.Refresh());
    CHECK(grid.IsExpanded(RenderingKey));
    bench.app.Shutdown();
}

// 검색: 낱말 AND(표시 이름·내부 이름·값 글자·검색 글자·묶음 이름), 고급 강제, 빈 결과 문구, 검색
// 테두리, 검색 뒤 펼침 복원(모두 접은 채 검색해도), 검색 중 펼침은 알리지 않음, 범주 이름은 보기
// 설정이 켜졌을 때만 맞고 그 자식을 모두 보인다.
TEST(ToolElements_PropertyGridSearchMatchesAllWordsAndRestoresExpansion) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.SetExpanded(RenderingKey, false));
    const usize notices = bench.source.expansions.Size();
    CHECK(!grid.IsSearchBorderShown());
    REQUIRE(grid.SetSearchText("LOC"));
    bench.Frame(0);
    CHECK(grid.SearchText() == "LOC" && grid.IsSearchBorderShown());
    CHECK(grid.IsItemVisible(LocationKey) && !grid.IsItemVisible(RotationKey));
    CHECK(!grid.IsItemVisible(RenderingKey) && !grid.IsItemVisible(PhysicsKey));

    REQUIRE(grid.SetSearchText("relative loc"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(LocationKey));
    REQUIRE(grid.SetSearchText("90"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(RotationKey) && !grid.IsItemVisible(LocationKey));
    REQUIRE(grid.SetSearchText("lighting"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(CastShadowKey) && grid.IsExpanded(RenderingKey));
    REQUIRE(grid.SetSearchText("mob"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(MobilityKey) && !grid.IsAdvancedExpanded(TransformKey));

    // 묶음 이름이 맞으면 자식이 모두 보이고 묶음이 펼쳐진다. 자식만 맞으면 그 자식만.
    REQUIRE(grid.SetSearchText("shadows"));
    bench.Frame(0);
    CHECK(grid.IsExpanded(ShadowsGroupKey));
    CHECK(grid.IsItemVisible(BiasKey) && grid.IsItemVisible(SoftnessKey));
    REQUIRE(grid.SetSearchText("soft"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(SoftnessKey) && !grid.IsItemVisible(BiasKey));

    REQUIRE(grid.SetSearchText("rotation xyz"));
    bench.Frame(0);
    CHECK(!grid.IsItemVisible(TransformKey));
    REQUIRE(grid.EmptyMessage());
    CHECK(grid.EmptyMessage()->GetVisibility() != Visibility::Collapsed);

    // 범주 이름은 보기 설정이 꺼져 있으면 맞지 않는다.
    REQUIRE(grid.SetSearchText("transform"));
    bench.Frame(0);
    CHECK(!grid.IsItemVisible(LocationKey));
    REQUIRE(grid.SetViewOptions({.showChildOnCategoryMatch = true}));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(LocationKey) && grid.IsItemVisible(RotationKey));
    CHECK(grid.IsItemVisible(MobilityKey));
    REQUIRE(grid.SetViewOptions({}));

    // 검색을 지우면 검색 전 펼침(Rendering 접힘·Shadows 접힘)이 돌아오고, 그 사이 알림은 없다.
    REQUIRE(grid.SetSearchText(""));
    bench.Frame(0);
    CHECK(!grid.IsExpanded(RenderingKey) && grid.IsExpanded(TransformKey));
    CHECK(!grid.IsExpanded(ShadowsGroupKey) && !grid.IsItemVisible(MobilityKey));
    CHECK(grid.EmptyMessage()->GetVisibility() == Visibility::Collapsed);
    CHECK(!grid.IsSearchBorderShown());
    CHECK(bench.source.expansions.Size() == notices);

    // 모두 접은 채 검색해도 끝나면 모두 접힌 상태로 돌아온다.
    grid.CollapseAll();
    REQUIRE(grid.SetSearchText("loc"));
    bench.Frame(0);
    CHECK(grid.IsExpanded(TransformKey) && grid.IsItemVisible(LocationKey));
    REQUIRE(grid.SetSearchText(""));
    bench.Frame(0);
    CHECK(!grid.IsExpanded(TransformKey) && !grid.IsItemVisible(LocationKey));
    bench.app.Shutdown();
}

// 수정된 것만 보기: 기본값과 다른 항목과 그 조상만 남고 빈 범주는 숨는다.
TEST(ToolElements_PropertyGridShowOnlyModifiedKeepsChangedRows) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.SetViewOptions({.showOnlyModified = true}));
    bench.Frame(0);
    CHECK(grid.ViewOptions().showOnlyModified);
    CHECK(grid.IsItemVisible(TransformKey) && grid.IsItemVisible(RotationKey));
    CHECK(!grid.IsItemVisible(LocationKey) && !grid.IsItemVisible(RenderingKey));
    CHECK(!grid.IsItemVisible(PhysicsKey) && !grid.IsItemVisible(LightingKey));
    REQUIRE(grid.SetViewOptions({}));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(LocationKey) && grid.IsItemVisible(RenderingKey));
    bench.app.Shutdown();
}

// 구획 단추(Docs/Design/UiToolkit 35.24절): 하나를 누르면 그 구획의 범주만, Ctrl은 더하고 빼기,
// All은 비우기다. 검색 중에는 구획으로 거르지 않고, 고른 구획이 사라지면 모두 보인다.
TEST(ToolElements_PropertyGridSectionsFilterCategories) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.source.offersSections = true;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    // 처음에는 꺼져 있다.
    CHECK(!grid.SectionButton("General"));
    REQUIRE(grid.SetViewOptions({.showSections = true}));
    bench.Frame(0);
    REQUIRE(grid.SectionButton("General") && grid.SectionButton("Rendering"));
    REQUIRE(grid.SectionButton(PropertyGridAllSectionId));
    CHECK(!grid.SectionButton(PropertyGridModifiedSectionId));
    const auto press = [&](StringView id) noexcept {
        bench.ClickElement(*grid.SectionButton(id));
        bench.Frame(0);
    };
    const auto isChecked = [&](StringView id) noexcept {
        return grid.SectionButton(id)->GetState() == CheckState::Checked;
    };
    const auto shows = [&](bool transform, bool rendering, bool physics, bool lighting) noexcept {
        return grid.IsItemVisible(TransformKey) == transform &&
               grid.IsItemVisible(RenderingKey) == rendering &&
               grid.IsItemVisible(PhysicsKey) == physics &&
               grid.IsItemVisible(LightingKey) == lighting;
    };
    CHECK(isChecked(PropertyGridAllSectionId) && shows(true, true, true, true));

    press("General");
    CHECK(isChecked("General") && !isChecked(PropertyGridAllSectionId));
    CHECK(shows(true, false, false, false) && bench.source.sectionNotices == 1);
    // 같은 단추를 다시 눌러도 그 하나가 남는다.
    press("General");
    CHECK(isChecked("General") && shows(true, false, false, false));
    press("Rendering");
    CHECK(!isChecked("General") && shows(false, true, false, true));

    bench.Hold(input::Key::LeftControl, true);
    press("General");
    CHECK(isChecked("General") && isChecked("Rendering") && shows(true, true, false, true));
    press("Rendering");
    bench.Hold(input::Key::LeftControl, false);
    CHECK(shows(true, false, false, false));

    // 검색은 모든 구획에서 찾고, 끝나면 구획으로 돌아온다.
    REQUIRE(grid.SetSearchText("visible"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(VisibleKey));
    REQUIRE(grid.SetSearchText(""));
    bench.Frame(0);
    CHECK(shows(true, false, false, false));

    // 고른 구획의 단추가 사라지면 All과 같고, 돌아오면 다시 거른다.
    press("Rendering");
    bench.source.hidesRenderingSection = true;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    CHECK(!grid.SectionButton("Rendering") && isChecked(PropertyGridAllSectionId));
    CHECK(shows(true, true, true, true));
    bench.source.hidesRenderingSection = false;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    CHECK(isChecked("Rendering") && shows(false, true, false, true));

    press(PropertyGridAllSectionId);
    CHECK(bench.source.selectedSections.IsEmpty() && shows(true, true, true, true));
    CHECK(bench.source.lostRecords == 0);
    bench.app.Shutdown();
}

// 도움 단추 Modified는 모든 구획의 바뀐 속성만 보인다. 구획 줄을 끄면 거르기도 꺼진다. 메뉴 항목은
// 구획을 주는 원본에만 있다.
TEST(ToolElements_PropertyGridSectionHelpersAndMenu) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    bench.ClickElement(*bench.grid->ViewOptionsButton());
    bench.Frame(0);
    REQUIRE(bench.MenuEntry("Show All Advanced Details"));
    CHECK(!bench.MenuEntry("Show Sections") && !bench.MenuEntry("Show Helper Sections"));
    bench.app.Shutdown();

    GridBench offering(allocator);
    offering.source.offersSections = true;
    REQUIRE(offering.Make());
    PropertyGrid& grid = *offering.grid;
    offering.ClickElement(*grid.ViewOptionsButton());
    offering.Frame(0);
    REQUIRE(offering.MenuEntry("Show Sections") && offering.MenuEntry("Show Helper Sections"));
    offering.ClickElement(*offering.MenuEntry("Show Sections"));
    offering.Frame(0);
    CHECK(grid.ViewOptions().showSections && grid.SectionButton("General"));
    REQUIRE(grid.SetViewOptions({.showSections = true, .showHelperSections = true}));
    offering.Frame(0);
    REQUIRE(grid.SectionButton(PropertyGridModifiedSectionId));
    offering.ClickElement(*grid.SectionButton(PropertyGridModifiedSectionId));
    offering.Frame(0);
    CHECK(grid.IsItemVisible(RotationKey) && !grid.IsItemVisible(LocationKey));
    CHECK(!grid.IsItemVisible(RenderingKey) && !grid.ViewOptions().showOnlyModified);
    REQUIRE(grid.SetViewOptions({}));
    offering.Frame(0);
    CHECK(!grid.SectionButton("General") && grid.IsItemVisible(LocationKey));
    CHECK(grid.IsItemVisible(RenderingKey));
    offering.app.Shutdown();
}

// 단추 줄의 자리(UE SDetailsView): 줄 여백 8·2·8·7, 단추 사이 4.
TEST(ToolElements_PropertyGridSectionRowSpacing) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.source.offersSections = true;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.SetViewOptions({.showSections = true}));
    bench.Frame(0);
    const Geometry& first = grid.SectionButton("General")->GetGeometry();
    const Geometry& second = grid.SectionButton("Rendering")->GetGeometry();
    CHECK(first.render.Apply({}).x == 8.0f);
    CHECK(second.render.Apply({}).x == first.render.Apply(first.size).x + 4.0f);
    CHECK(second.render.Apply({}).y == first.render.Apply({}).y);
    bench.app.Shutdown();
}

// 준 거르기는 보기 메뉴의 Show Only Modified 다음에 있다. 고르면 준 쪽을 부르고 체크가 따라간다.
TEST(ToolElements_PropertyGridCustomFilter) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bool isActive = false;
    auto filter = SharedPtr<PropertyGridCustomFilter>::TryMake(
        allocator,
        PropertyGridCustomFilter{
            .label = Text::FromValue("Show Only Loud Rows"),
            .isActive = Delegate<bool()>::CreateLambda([&]() noexcept { return isActive; }),
            .toggle = Delegate<void()>::CreateLambda([&]() noexcept { isActive = !isActive; })});
    REQUIRE(filter);
    bench.customFilter = filter.Value();
    REQUIRE(bench.Make());
    bench.ClickElement(*bench.grid->ViewOptionsButton());
    bench.Frame(0);
    MenuRow* row = bench.MenuEntry("Show Only Loud Rows");
    REQUIRE(row && bench.MenuEntry("Show Only Modified Properties"));
    const auto top = [](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({0, 0}).y;
    };
    CHECK(top(*row) > top(*bench.MenuEntry("Show Only Modified Properties")));
    CHECK(top(*row) < top(*bench.MenuEntry("Show All Advanced Details")));
    row->Invoke();
    CHECK(isActive && bench.grid->ViewOptions() == PropertyGridViewOptions{});
    bench.app.Shutdown();
}

// 강조 이동: 접힌 범주의 고급 항목도 조상·고급을 펼쳐 보이고 강조한다(펼침은 알린다). 없는 키는
// NotFound, 0은 지움.
TEST(ToolElements_PropertyGridHighlightItemRevealsTheRow) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.SetExpanded(TransformKey, false));
    bench.Frame(0);
    CHECK(!grid.IsItemVisible(MobilityKey));
    REQUIRE(grid.HighlightItem(MobilityKey));
    bench.Frame(0);
    CHECK(grid.IsExpanded(TransformKey) && grid.IsAdvancedExpanded(TransformKey));
    CHECK(grid.IsItemVisible(MobilityKey) && grid.RowElement(MobilityKey));
    CHECK(bench.source.Notified(TransformKey, false, true) &&
          bench.source.Notified(TransformKey, true, true));
    REQUIRE(grid.HighlightedItem());
    CHECK(*grid.HighlightedItem() == MobilityKey);
    // 고급만 가진 접힌 범주의 항목도 보인다.
    REQUIRE(grid.HighlightItem(MassKey));
    bench.Frame(0);
    CHECK(grid.IsExpanded(PhysicsKey) && grid.IsItemVisible(MassKey));
    CHECK(grid.HighlightItem(999).Error() == ErrorCode::NotFound);
    CHECK(grid.HighlightItem(TransformKey | PropertyGridAdvancedKeyBit).Error() ==
          ErrorCode::NotFound);
    REQUIRE(grid.HighlightItem(0));
    CHECK(!grid.HighlightedItem());
    bench.app.Shutdown();
}

// 복사·붙여넣기 단축: Shift+오른쪽 누름 복사, Shift+왼쪽 누름 붙여넣기. 읽기 전용·편집 조건 끔·
// CanPaste 거짓은 붙여넣지 않는다. 범주 행에는 단축이 없다(Shift+오른쪽은 메뉴). 동작한 행은 0.5초
// 맥박을 받는다.
TEST(ToolElements_PropertyGridCopyPasteShortcuts) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    bench.Hold(input::Key::LeftShift, true);
    bench.Click(bench.RowCenter(LocationKey), input::MouseButton::Right);
    bench.Click(bench.RowCenter(LocationKey));
    bench.Click(bench.RowCenter(VisibleKey));
    bench.Click(bench.RowCenter(RotationKey));
    bench.Click(bench.RowCenter(NotesKey));
    bench.Click(bench.RowCenter(TransformKey), input::MouseButton::Right);
    bench.Hold(input::Key::LeftShift, false);
    bench.Frame(0);
    REQUIRE(bench.source.copies.Size() == 1);
    CHECK(bench.source.copies[0] == LocationKey);
    REQUIRE(bench.source.pastes.Size() == 1);
    CHECK(bench.source.pastes[0] == LocationKey);
    CHECK(grid.RowMenu()->IsOpen() && bench.MenuEntry("Copy All Properties in Category"));
    grid.RowMenu()->Close();
    CHECK(grid.PulseAmount(LocationKey) > 0.99f && grid.PulseAmount(RotationKey) == 0);
    bench.Frame(GridPastPulse);
    bench.Frame(0);
    CHECK(grid.PulseAmount(LocationKey) == 0);

    // 묶음 머리도 원본에 묻는다(펼침은 바꾸지 않는다 — 29장 ST6d6).
    REQUIRE(grid.SetExpanded(LightingKey, true));
    bench.Frame(0);
    const bool expanded = grid.IsExpanded(ShadowsGroupKey);
    bench.Hold(input::Key::LeftShift, true);
    bench.Click(bench.RowCenter(ShadowsGroupKey), input::MouseButton::Right);
    bench.Click(bench.RowCenter(ShadowsGroupKey));
    bench.Hold(input::Key::LeftShift, false);
    bench.Frame(0);
    REQUIRE(bench.source.copies.Size() == 2 && bench.source.pastes.Size() == 2);
    CHECK(bench.source.copies[1] == ShadowsGroupKey);
    CHECK(bench.source.pastes[1] == ShadowsGroupKey);
    CHECK(grid.IsExpanded(ShadowsGroupKey) == expanded);
    CHECK(!grid.RowMenu()->IsOpen());
    CHECK(bench.source.lostRecords == 0);
    bench.app.Shutdown();
}

// 행 메뉴: 누른 자리에 열리고, 항목은 Expansion(자식 있을 때) → Edit 순서다. Paste는 읽기 전용·
// CanPaste 거짓이면 꺼진다. 묶음·범주는 "in Group"·"in Category" 항목이다. 이름 복사는 클립보드로
// 간다(내부 이름이 없으면 표시 이름).
TEST(ToolElements_PropertyGridRowMenuEntries) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.RowMenu());
    const Vec2 at = bench.RowCenter(LocationKey);
    bench.Click(at, input::MouseButton::Right);
    bench.Frame(0);
    REQUIRE(grid.RowMenu()->IsOpen());
    MenuRow* copy = bench.MenuEntry("Copy");
    REQUIRE(copy && bench.MenuEntry("Paste") && bench.MenuEntry("Copy Display Name"));
    CHECK(bench.MenuEntry("Paste")->IsEnabled() && !bench.MenuEntry("Collapse All"));
    auto bounds = copy->GetGeometry().WindowBounds();
    REQUIRE(bounds);
    CHECK(bounds.Value().min.y >= at.y - 1 && bounds.Value().min.y < at.y + 40);
    REQUIRE(bench.MenuEntry("Copy Internal Name"));
    bench.MenuEntry("Copy Internal Name")->Invoke();
    CHECK(GridClipboard() == "RelativeLocation");

    REQUIRE(grid.OpenRowMenu(RotationKey));
    bench.Frame(0);
    REQUIRE(bench.MenuEntry("Paste") && bench.MenuEntry("Copy Internal Name"));
    CHECK(!bench.MenuEntry("Paste")->IsEnabled());
    bench.MenuEntry("Copy Internal Name")->Invoke();
    CHECK(GridClipboard() == "Rotation");

    REQUIRE(grid.OpenRowMenu(VisibleKey));
    bench.Frame(0);
    REQUIRE(bench.MenuEntry("Paste"));
    CHECK(!bench.MenuEntry("Paste")->IsEnabled());
    grid.RowMenu()->Close();

    REQUIRE(grid.SetExpanded(LightingKey, true));
    bench.Frame(0);
    REQUIRE(grid.OpenRowMenu(ShadowsGroupKey));
    bench.Frame(0);
    CHECK(bench.MenuEntry("Copy All Properties in Group") &&
          bench.MenuEntry("Paste All Properties in Group") && bench.MenuEntry("Expand All"));
    REQUIRE(bench.MenuEntry("Expand All"));
    bench.MenuEntry("Expand All")->Invoke();
    bench.Frame(0);
    CHECK(grid.IsExpanded(ShadowsGroupKey));

    REQUIRE(grid.OpenRowMenu(TransformKey));
    bench.Frame(0);
    CHECK(bench.MenuEntry("Copy All Properties in Category") &&
          bench.MenuEntry("Paste All Properties in Category") && bench.MenuEntry("Collapse All"));
    grid.RowMenu()->Close();
    CHECK(grid.OpenRowMenu(TransformKey | PropertyGridAdvancedKeyBit).Error() ==
          ErrorCode::NotFound);
    CHECK(grid.OpenRowMenu(999).Error() == ErrorCode::NotFound);
    bench.app.Shutdown();
}

// 편집 조건 섞임(여러 대상의 값이 갈림)은 미정 모양이고 이름·값은 편집 가능이며, 누르면 켬(true)을
// 원본에 알린다(35.12절).
TEST(ToolElements_PropertyGridEditConditionIndeterminate) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.source.notesMixed = true;
    REQUIRE(bench.Make());
    PropertyGridPropertyRow* notes = bench.PropertyRow(NotesKey);
    REQUIRE(notes && notes->EditCondition() && notes->ValueElement() && notes->NameLabel());
    CHECK(notes->EditCondition()->GetState() == CheckState::Indeterminate);
    CHECK(notes->ValueElement()->IsEnabled() && notes->NameLabel()->GetRenderOpacity() == 1.0f);
    bench.ClickElement(*notes->EditCondition());
    CHECK(bench.source.editConditionChanges == 1 && bench.source.notesEnabled);
    REQUIRE(bench.grid->UpdateItemStates());
    CHECK(notes->EditCondition()->GetState() == CheckState::Checked);
    bench.app.Shutdown();
}

// 읽기 전용 행의 체크 상자와 되돌리기는 꺼지고, 원본이 허락하면 켜진다(값 칸은 계속 잠긴다).
// 체크 상자의 툴팁은 원본이 줄 때만 있다(35.18절).
TEST(ToolElements_PropertyGridEditConditionWhenReadOnly) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.source.notesEnabled = true;
    bench.source.notesReadOnly = true;
    bench.source.notesResetVisible = true;
    REQUIRE(bench.Make());
    PropertyGridPropertyRow* notes = bench.PropertyRow(NotesKey);
    REQUIRE(notes && notes->EditCondition() && notes->ValueElement() && notes->ResetButton());
    CHECK(!notes->EditCondition()->HasToolTip());
    CHECK(!notes->EditCondition()->IsEnabled());
    CHECK(!notes->ResetButton()->Differs() && !notes->ResetButton()->IsEnabled());

    bench.source.notesToggleWhenReadOnly = true;
    REQUIRE(bench.grid->UpdateItemStates());
    CHECK(notes->EditCondition()->IsEnabled());
    CHECK(notes->ResetButton()->Differs() && notes->ResetButton()->IsEnabled());
    CHECK(!notes->ValueElement()->IsEnabled());
    CHECK(notes->NameLabel()->GetRenderOpacity() == 1.0f);
    bench.ClickElement(*notes->EditCondition());
    CHECK(bench.source.editConditionChanges == 1 && !bench.source.notesEnabled);

    bench.source.notesToggleToolTip = Text::FromValue("Overrides the note");
    REQUIRE(bench.grid->Refresh());
    bench.Frame(0);
    notes = bench.PropertyRow(NotesKey);
    REQUIRE(notes && notes->EditCondition());
    CHECK(notes->EditCondition()->HasToolTip());
    bench.app.Shutdown();
}

// 편집 조건 체크 상자와 되돌리기 단추가 원본으로 간다. 열 비율은 모든 행이 함께 쓰고, 저장 알림은
// 분할선 끌기를 놓을 때 한 번이다(비율이 그대로면 없다).
TEST(ToolElements_PropertyGridEditConditionResetAndSharedColumns) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    PropertyGridPropertyRow* notes = bench.PropertyRow(NotesKey);
    REQUIRE(notes);
    REQUIRE(notes->EditCondition() && notes->ValueElement() && notes->NameLabel());
    CHECK(notes->EditCondition()->GetState() == CheckState::Unchecked);
    CHECK(!notes->ValueElement()->IsEnabled() && notes->NameLabel()->GetRenderOpacity() < 1.0f);
    Element* notesValue = notes->ValueElement();
    bench.ClickElement(*notes->EditCondition());
    CHECK(bench.source.editConditionChanges == 1 && bench.source.notesEnabled);
    // 상태만 다시 읽는다 — 값 칸은 그대로(다시 만들지 않음)이고 이름·값이 살아난다.
    REQUIRE(grid.UpdateItemStates());
    CHECK(notes->ValueElement() == notesValue && notesValue->IsEnabled());
    CHECK(notes->NameLabel()->GetRenderOpacity() == 1.0f);
    CHECK(notes->EditCondition()->GetState() == CheckState::Checked);
    CHECK(!bench.PropertyRow(LocationKey)->EditCondition());

    PropertyGridPropertyRow* rotation = bench.PropertyRow(RotationKey);
    REQUIRE(rotation);
    REQUIRE(rotation->ResetButton());
    bench.ClickElement(*rotation->ResetButton());
    REQUIRE(bench.source.resets.Size() == 1);
    CHECK(bench.source.resets[0] == RotationKey);
    CHECK(rotation->ResetButton()->Differs());
    bench.source.rotationDiffers = false;
    REQUIRE(grid.UpdateItemStates());
    CHECK(!rotation->ResetButton()->Differs());
    CHECK(!rotation->ResetButton()->IsEnabled());
    // 읽기 전용 행은 되돌리기 자리를 두되(빈 아이콘·비활성) 값 칸을 끈다.
    PropertyGridPropertyRow* visible = bench.PropertyRow(VisibleKey);
    REQUIRE(visible && visible->ResetButton() && visible->ValueElement());
    CHECK(!visible->ResetButton()->Differs() && !visible->ResetButton()->IsEnabled());
    CHECK(!visible->ValueElement()->IsEnabled());

    // 이름|값 손잡이를 끌어 놓는다 — 다른 행의 이름 칸도 같은 폭이고 저장 알림은 놓을 때 한 번이다.
    PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
    REQUIRE(location && location->Columns() && rotation->Columns());
    Splitter& split = *location->Columns();
    const float handle = split.SlotOffset(1) - PropertyGridSplitterThickness * 0.5f;
    const Vec2 grab = split.GetGeometry().render.Apply({handle, split.GetGeometry().size.y * 0.5f});
    bench.Route(PointerEventType::Move, grab, input::MouseButton::Left);
    CHECK(bench.ratioNotices == 0);
    bench.Route(PointerEventType::Down, grab, input::MouseButton::Left);
    bench.Route(PointerEventType::Move, grab + Vec2{GridSplitterDrag, 0}, input::MouseButton::Left);
    CHECK(bench.ratioNotices == 0);
    bench.Route(PointerEventType::Up, grab + Vec2{GridSplitterDrag, 0}, input::MouseButton::Left);
    bench.Frame(0);
    CHECK(bench.ratioNotices == 1 && bench.ratio == grid.Columns().ValueRatio());
    CHECK(grid.Columns().ValueRatio() > PropertyGridValueColumnRatio);
    CHECK(rotation->Columns()->SlotLength(0) == location->Columns()->SlotLength(0));
    // 비율이 그대로인 놓기는 알리지 않는다.
    grid.ColumnsResizeFinished();
    CHECK(bench.ratioNotices == 1);
    grid.Columns().SetValueRatio(2.0f);
    CHECK(grid.Columns().ValueRatio() < 1.0f);
    bench.app.Shutdown();
}

// Ctrl+Shift+C 모두 접기, Ctrl+Shift+X 모두 펼치기(격자 안 초점) — 바뀐 키마다 알린다. 모두
// 펼치기는 걸러져 안 보이는 마디의 펼침을 지우지 않는다.
TEST(ToolElements_PropertyGridKeyboardCollapsesAndExpandsAll) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.Tree());
    REQUIRE(bench.app.SetFocus(0, *grid.Tree()));
    bench.Hold(input::Key::LeftControl, true);
    bench.Hold(input::Key::LeftShift, true);
    bench.Press(input::Key::C);
    bench.Frame(0);
    CHECK(!grid.IsExpanded(TransformKey) && !grid.IsExpanded(RenderingKey));
    CHECK(bench.source.Notified(TransformKey, false, false) &&
          bench.source.Notified(RenderingKey, false, false));
    bench.Press(input::Key::X);
    bench.Hold(input::Key::LeftShift, false);
    bench.Hold(input::Key::LeftControl, false);
    bench.Frame(0);
    CHECK(grid.IsExpanded(TransformKey) && grid.IsExpanded(TagsKey));
    CHECK(grid.IsItemVisible(FirstTagKey) && bench.source.Notified(TagsKey, false, true));

    // 수정된 것만 보기로 Tags가 걸러진 채 모두 펼치기 — Tags 펼침이 남는다.
    REQUIRE(grid.SetViewOptions({.showOnlyModified = true}));
    REQUIRE(grid.ExpandAll());
    REQUIRE(grid.SetViewOptions({}));
    bench.Frame(0);
    CHECK(grid.IsExpanded(TagsKey) && grid.IsItemVisible(FirstTagKey));
    CHECK(bench.source.lostRecords == 0);
    bench.app.Shutdown();
}

// 행 초점 이동(Rocks 추가 — 35.5절): ↓ 다음 행, Enter 값 칸 첫 초점(편집 조건 체크 상자보다 먼저),
// Escape 행으로, ← 범주 접기, 고급 행 Enter·←/→. 저장 키는 "{viewId}/{persistId}"(고급은
// "/Advanced")다.
TEST(ToolElements_PropertyGridRowFocusNavigationAndPersistKeys) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    Element* location = grid.RowElement(LocationKey);
    REQUIRE(location);
    REQUIRE(bench.app.SetFocus(0, *location, FocusCause::Navigation));
    bench.Press(input::Key::Down);
    bench.Frame(0);
    CHECK(bench.app.GetFocus(0).Get() == grid.RowElement(RotationKey));

    // Notes 편집 조건을 켜야 값 칸 체크 상자가 초점을 받는다.
    bench.source.notesEnabled = true;
    REQUIRE(grid.UpdateItemStates());
    Element* notesRow = grid.RowElement(NotesKey);
    REQUIRE(notesRow && bench.source.notesValueCheck);
    REQUIRE(bench.app.SetFocus(0, *notesRow, FocusCause::Navigation));
    bench.Press(input::Key::Enter);
    CHECK(bench.app.GetFocus(0).Get() == bench.source.notesValueCheck);
    bench.Press(input::Key::Escape);
    CHECK(bench.app.GetFocus(0).Get() == notesRow);
    // 값 칸에 초점 받을 것이 없으면 행 안 첫 초점(편집 조건 체크 상자)이다.
    bench.source.notesEnabled = false;
    REQUIRE(grid.UpdateItemStates());
    bench.Press(input::Key::F2);
    SharedPtr<Element> inside = bench.app.GetFocus(0);
    CHECK(inside && inside.Get() != notesRow && inside->IsWithin(*notesRow));

    // 고급 행: Enter 토글(초점은 고급 행에 남는다), ← 접기, → 펼치기.
    const uint64 advancedRow = TransformKey | PropertyGridAdvancedKeyBit;
    Element* toggle = grid.RowElement(advancedRow);
    REQUIRE(toggle);
    REQUIRE(bench.app.SetFocus(0, *toggle, FocusCause::Navigation));
    bench.Press(input::Key::Enter);
    bench.Frame(0);
    CHECK(grid.IsAdvancedExpanded(TransformKey));
    CHECK(bench.app.GetFocus(0).Get() == grid.RowElement(advancedRow));
    bench.Press(input::Key::Left);
    bench.Frame(0);
    CHECK(!grid.IsAdvancedExpanded(TransformKey));
    bench.Press(input::Key::Right);
    bench.Frame(0);
    CHECK(grid.IsAdvancedExpanded(TransformKey));

    Element* transform = grid.RowElement(TransformKey);
    REQUIRE(transform);
    REQUIRE(bench.app.SetFocus(0, *transform, FocusCause::Navigation));
    bench.Press(input::Key::Left);
    bench.Frame(0);
    CHECK(!grid.IsExpanded(TransformKey));

    PropertyGridItem item{};
    REQUIRE(bench.source.Describe(TransformKey, item));
    auto plain = grid.MakePersistKey(item, false);
    auto advanced = grid.MakePersistKey(item, true);
    REQUIRE(plain && advanced);
    CHECK(plain.Value().View() == "Sample/Sample");
    CHECK(advanced.Value().View() == "Sample/Sample/Advanced");
    bench.app.Shutdown();
}

// 초점이 속성 행을 떠날 때만 원본에 알린다. 행에서 값 칸으로 옮긴 초점은 떠난 것이 아니다.
TEST(ToolElements_PropertyGridRowFocusLeft) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    bench.source.notesEnabled = true;
    REQUIRE(grid.UpdateItemStates());
    Element* notes = grid.RowElement(NotesKey);
    Element* location = grid.RowElement(LocationKey);
    REQUIRE(notes && location && bench.source.notesValueCheck);

    REQUIRE(bench.app.SetFocus(0, *notes, FocusCause::Navigation));
    REQUIRE(bench.app.SetFocus(0, *bench.source.notesValueCheck));
    CHECK(bench.source.focusLeft.IsEmpty());
    REQUIRE(bench.app.SetFocus(0, *location, FocusCause::Navigation));
    REQUIRE(bench.source.focusLeft.Size() == 1);
    CHECK(bench.source.focusLeft[0] == NotesKey);
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    REQUIRE(bench.source.focusLeft.Size() == 2);
    CHECK(bench.source.focusLeft[1] == LocationKey);
    bench.app.Shutdown();
}

// 넘치면 스크롤 막대가 보이고 표 오른쪽이 16 비며 막대가 목록 위치를 따른다. 반납 행 안의 초점은
// 지워진다. 이름 공장·한 행 공장의 요소가 행에 들어간다.
TEST(ToolElements_PropertyGridScrollBarRowFocusAndFactories) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.Tree() && grid.VerticalScrollBar());
    CHECK(grid.Tree()->RowAreaWidth() == bench.window.x);
    CHECK(!grid.Tree()->IsScrollbarVisible());
    bench.window = PropertyGridShortWindow;
    bench.Frame(0);
    // 목록 막대가 16 칸을 비우고, 스타일 두께 막대가 칸 가운데다(38장·35.13).
    CHECK(grid.Tree()->IsScrollbarVisible());
    CHECK(grid.Tree()->RowAreaWidth() == bench.window.x - PropertyGridScrollBarWidth);
    const float thickness = grid.VerticalScrollBar()->GetStyle().thickness;
    const float side = (PropertyGridScrollBarWidth - thickness) * 0.5f;
    CHECK(grid.VerticalScrollBar()->GetGeometry().size.x == thickness);
    CHECK(grid.VerticalScrollBar()->GetGeometry().layout.Apply({}).x ==
          grid.Tree()->GetGeometry().layout.Apply({}).x + grid.Tree()->GetGeometry().size.x - side -
              thickness);
    // 막대가 나타난 그 배치에서 이미 폭·높이가 있다(측정에서 빠지지 않는다).
    CHECK(grid.VerticalScrollBar()->GetGeometry().size.x > 0 &&
          grid.VerticalScrollBar()->GetGeometry().size.y > 0);
    REQUIRE(grid.Tree()->SetScrollOffset(grid.Tree()->MaxScrollOffset()));
    bench.Frame(0);
    CHECK(grid.VerticalScrollBar()->Offset() > 0);
    REQUIRE(grid.Tree()->SetScrollOffset(0));
    bench.window = PropertyGridTestWindow;
    bench.Frame(0);
    CHECK(grid.Tree()->RowAreaWidth() == bench.window.x);

    // 값 칸 안 초점을 둔 채 그 행이 걸러지면 초점이 남지 않는다.
    bench.source.notesEnabled = true;
    REQUIRE(grid.UpdateItemStates());
    REQUIRE(bench.source.notesValueCheck);
    REQUIRE(bench.app.SetFocus(0, *bench.source.notesValueCheck));
    REQUIRE(grid.SetExpanded(TransformKey, false));
    bench.Frame(0);
    SharedPtr<Element> focus = bench.app.GetFocus(0);
    CHECK(!focus || !focus->IsWithin(*grid.Tree()));

    // 열 경계는 깊이(1·2)·편집 조건 체크 상자·이름 뒤 확장과 상관없이 같다(들여쓰기·체크 상자·
    // 확장은 이름 칸 안 — UE NameColumnBox).
    REQUIRE(grid.SetExpanded(TransformKey, true));
    REQUIRE(grid.SetExpanded(TagsKey, true));
    bench.Frame(0);
    const uint64 alignedKeys[] = {LocationKey, RotationKey, NotesKey, FirstTagKey, VisibleKey};
    Optional<float> valueX;
    for (uint64 key : alignedKeys) {
        PropertyGridPropertyRow* aligned = bench.PropertyRow(key);
        REQUIRE(aligned && aligned->Columns() && aligned->Columns()->ChildCount() == 3);
        auto bounds = aligned->Columns()->ChildAt(1)->GetGeometry().WindowBounds();
        REQUIRE(bounds);
        if (!valueX) {
            valueX = bounds.Value().min.x;
        }

        CHECK(bounds.Value().min.x == *valueX);
    }

    PropertyGridPropertyRow* rotationRow = bench.PropertyRow(RotationKey);
    REQUIRE(rotationRow && bench.source.nameExtension);
    CHECK(bench.source.nameExtension->IsWithin(*rotationRow->Columns()->ChildAt(0)));

    // 이름 공장(Cast Shadow)·한 행 공장(Bias)이다.
    REQUIRE(grid.SetExpanded(LightingKey, true));
    REQUIRE(grid.SetExpanded(ShadowsGroupKey, true));
    bench.Frame(0);
    Element* shadow = grid.RowElement(CastShadowKey);
    Element* bias = grid.RowElement(BiasKey);
    REQUIRE(shadow && bias && bench.source.customName && bench.source.wholeRow);
    CHECK(bench.source.customName->IsWithin(*shadow));
    CHECK(bench.source.wholeRow->IsWithin(*bias));
    PropertyGridPropertyRow* biasRow = bench.PropertyRow(BiasKey);
    REQUIRE(biasRow);
    CHECK(biasRow->ValueElement() == bench.source.wholeRow && !biasRow->ResetButton());
    bench.app.Shutdown();
}

// 범주 이름과 그 아래 최상위 속성 이름은 같은 x에서 시작한다(UE — 편집 조건이 없어도 그 칸의 여백은
// 남는다). 화면 배율이 정수가 아니어도 같다.
TEST(ToolElements_PropertyGridNamesAlignWithTheirCategory) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    const auto left = [](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).x;
    };
    const float scales[] = {1.0f, 1.25f, 1.5f, 2.0f};
    for (const float scale : scales) {
        bench.grid->InvalidateLayout();
        REQUIRE(bench.app.PrepareLayout(Geometry::Root(bench.window, {}), scale));
        Element* category = bench.grid->RowElement(TransformKey);
        PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
        REQUIRE(category && category->ChildCount() == 1 && location && location->NameLabel());
        const Element& stack = *category->ChildAt(0);
        REQUIRE(stack.ChildCount() >= 2);
        CHECK(left(*stack.ChildAt(1)) == left(*location->NameLabel()));
    }

    bench.app.Shutdown();
}

// 위 줄을 숨기면 검색 상자·보기 설정 단추가 없고 SetSearchText로 거른다(프로젝트 설정 창 —
// 35.11.32). 처음 볼 때 빈 범주에 나중에 자식이 생겨도 처음 펼침(범주 펼침)을 따른다.
TEST(ToolElements_PropertyGridHiddenFilterAreaAndLateChildren) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.showFilterArea = false;
    bench.source.emptyLighting = true;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    CHECK(!grid.Search() && !grid.ViewOptionsButton());
    REQUIRE(grid.SetSearchText("loc"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(LocationKey) && !grid.IsItemVisible(RotationKey));
    REQUIRE(grid.SetSearchText(""));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(RotationKey) && !grid.IsItemVisible(LightingKey));

    bench.source.emptyLighting = false;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    CHECK(grid.IsExpanded(LightingKey) && grid.IsItemVisible(ShadowsGroupKey));
    bench.app.Shutdown();
}

// 여백은 EditorStyle "PropertyGrid.*" 키를 따른다(Docs/Design/UiToolkit 42.7절 UWS3b2): 검색 줄·표·
// 빈 결과 칸은 바로, 행(속성·원소·범주·고급)은 다시 묶을 때 새 값을 받는다.
TEST(ToolElements_PropertyGridSpacingFollowsTheme) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.SetExpanded(TagsKey, true));
    bench.Frame(0);
    const PropertyGridSpacing defaults = ResolvePropertyGridSpacing(
        [](const auto& key) noexcept { return DefaultMetricValue(key); });
    CHECK(grid.Spacing() == defaults);
    CHECK(defaults.searchPadding == PropertyGridSearchPaddingValue);
    CHECK(defaults.emptyMessagePadding.y == PropertyGridEmptyMessageTop);

    REQUIRE(editor->Set<float>(PropertyGridExpanderPaddingMetric.name, 4.0f));
    REQUIRE(editor->Set<float>(PropertyGridNamePaddingMetric.name, 5.0f));
    REQUIRE(editor->Set<float>(PropertyGridNameExtensionPaddingMetric.name, 6.0f));
    REQUIRE(editor->Set<float>(PropertyGridCategoryNamePaddingMetric.name, 7.0f));
    REQUIRE(editor->Set<float>(PropertyGridCategoryBottomPaddingMetric.name, 3.0f));
    REQUIRE(editor->Set<float>(PropertyGridSearchPaddingMetric.name, 9.0f));
    REQUIRE(editor->Set<float>(PropertyGridIndexGapMetric.name, 5.0f));
    REQUIRE(editor->Set<float>(PropertyGridElementMenuGapMetric.name, 4.0f));
    REQUIRE(editor->Set<float>(PropertyGridWarningIconGapMetric.name, 8.0f));
    REQUIRE(editor->Set<Vec4>(PropertyGridWarningPaddingMetric.name, Vec4(0, 1, 5, 6)));
    REQUIRE(editor->Set<Vec4>(PropertyGridValuePaddingMetric.name, Vec4(14, 0, 3, 0)));
    REQUIRE(editor->Set<Vec4>(PropertyGridRightPaddingMetric.name, Vec4(3, 0, 3, 0)));
    REQUIRE(editor->Set<Vec4>(PropertyGridTablePaddingMetric.name, Vec4(0, 0, 0, 3)));
    REQUIRE(editor->Set<Vec4>(PropertyGridEmptyMessagePaddingMetric.name, Vec4(4, 30, 4, 4)));
    bench.Frame(0);
    bench.Frame(0);
    CHECK(grid.Spacing().searchPadding == 9.0f && grid.Spacing().valuePadding == Vec4(14, 0, 3, 0));
    CHECK(grid.Spacing().warningIconGap == 8.0f &&
          grid.Spacing().warningPadding == Vec4(0, 1, 5, 6));
    const auto before = [](const Element& child) noexcept {
        return StaticElementCast<StackPanel>(child.Parent())->FindSlotLayout(child)->before;
    };

    // 격자 칸: 검색 상자 네 변, 트리 칸, 빈 결과 칸.
    const Element& bar = *grid.Search()->Parent();
    const StackSlot* searchSlot = StaticElementCast<StackPanel>(bar).FindSlotLayout(*grid.Search());
    REQUIRE(searchSlot);
    CHECK(searchSlot->before == 9.0f && searchSlot->after == 9.0f &&
          searchSlot->crossBefore == 9.0f && searchSlot->crossAfter == 9.0f);
    CHECK(before(bar) == 0.0f && before(*grid.ViewOptionsButton()) == 0.0f);
    CHECK(StaticElementCast<Frame>(grid.Tree()->Parent())->GetPadding() == Vec4(0, 0, 0, 3));
    CHECK(StaticElementCast<Frame>(grid.EmptyMessage()->Parent())->GetPadding() ==
          Vec4(4, 30, 4, 4));

    // 속성 행: 값 칸·오른쪽 열 칸·이름 앞·화살표 앞.
    PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
    REQUIRE(location && location->ValueElement() && location->ResetButton() &&
            location->NameLabel());
    // 값 부품 → 쌓기 → 폭 제한(SizeBox — 35.16절) → 값 칸 Frame이다.
    const Element* valueCell = location->ValueElement()->Parent()->Parent()->Parent();
    CHECK(StaticElementCast<Frame>(valueCell)->GetPadding() == Vec4(14, 0, 3, 0));
    CHECK(StaticElementCast<Frame>(location->ResetButton()->Parent())->GetPadding() ==
          Vec4(3, 0, 3, 0));
    // 이름 여백 5에 빈 편집 조건 칸의 여백 4가 더해진다.
    CHECK(before(*location->NameLabel()) == 9.0f);
    const Element& nameCell = *location->NameLabel()->Parent();
    usize expanderGaps = 0;
    for (usize i = 0; i < nameCell.ChildCount(); ++i) {
        const auto* slot =
            StaticElementCast<StackPanel>(nameCell).FindSlotLayout(*nameCell.ChildAt(i));
        expanderGaps += slot && slot->minSize == PropertyGridExpanderWidth && slot->before == 4.0f;
    }

    CHECK(expanderGaps == 1);

    // 원소 행: "Index"와 "[n]" 사이, 원소 메뉴 단추 앞.
    PropertyGridPropertyRow* second = bench.PropertyRow(SecondTagKey);
    REQUIRE(second && second->NameLabel() && second->ElementMenu());
    const Element& word = *second->NameLabel();
    const auto& nameStack = StaticElementCast<StackPanel>(*word.Parent());
    // "Index"·"["·n·"]" 네 칸이다.
    REQUIRE(nameStack.ChildCount() == 4);
    CHECK(nameStack.FindSlotLayout(*nameStack.ChildAt(1))->before == 5.0f);
    CHECK(before(*second->ElementMenu()) == 4.0f);

    // 범주 행: 화살표 앞·이름 앞, 아래 여백(줄 높이 = 행 높이 - 3).
    Element* category = grid.RowElement(TransformKey);
    REQUIRE(category && category->ChildCount() == 1);
    const auto& categoryStack = StaticElementCast<StackPanel>(*category->ChildAt(0));
    REQUIRE(categoryStack.ChildCount() == 2);
    CHECK(categoryStack.FindSlotLayout(*categoryStack.ChildAt(0))->before == 4.0f);
    CHECK(categoryStack.FindSlotLayout(*categoryStack.ChildAt(1))->before == 7.0f);
    CHECK(categoryStack.GetGeometry().size.y == category->GetGeometry().size.y - 3);

    // 고급 행(칸을 다시 쓰는 행): 화살표 앞·글자 앞.
    Element* advanced = grid.RowElement(TransformKey | PropertyGridAdvancedKeyBit);
    REQUIRE(advanced && advanced->ChildCount() >= 1);
    const auto& advancedStack = StaticElementCast<StackPanel>(*advanced->ChildAt(0));
    REQUIRE(advancedStack.ChildCount() == 2);
    CHECK(advancedStack.FindSlotLayout(*advancedStack.ChildAt(0))->before == 4.0f);
    CHECK(advancedStack.FindSlotLayout(*advancedStack.ChildAt(1))->before == 7.0f);
    // 이름 뒤 확장(회전 행)은 이름 뒤 간격이다.
    REQUIRE(bench.source.nameExtension);
    CHECK(before(*bench.source.nameExtension) == 6.0f);

    // 음수 키 하나면 묶음 전체를 받지 않는다(Warning — 행은 옛 값 그대로 지어진다).
    REQUIRE(editor->Set<float>(PropertyGridIndexGapMetric.name, -1.0f));
    bench.Frame(0);
    bench.Frame(0);
    CHECK(grid.Spacing().indexGap == 5.0f);
    PropertyGridPropertyRow* kept = bench.PropertyRow(SecondTagKey);
    REQUIRE(kept && kept->NameLabel());
    const auto& keptStack = StaticElementCast<StackPanel>(*kept->NameLabel()->Parent());
    REQUIRE(keptStack.ChildCount() == 4);
    CHECK(keptStack.FindSlotLayout(*keptStack.ChildAt(1))->before == 5.0f);
    bench.app.Shutdown();
}

namespace {

// 요소의 창 기준 왼쪽 x다.
float GridElementLeft(const Element& element) noexcept {
    return element.GetGeometry().layout.Apply({}).x;
}

} // namespace

// 값 칸 폭(35.16절 — UE SConstrainedBox·HAlign_Left): 값은 max(최소, 내용 폭)으로 값 열 왼쪽
// 여백 뒤에 붙고, 최대가 최소보다 클 때만 최대로 자른다(최소 = 최대면 "적어도 최소"). 폭을 주지
// 않으면 125, bool 0·0은 내용 폭, 벡터 셋은 375다. 열이 좁으면 열 폭으로 준다. 배열 머리 기본은
// 170이다.
TEST(ToolElements_PropertyGridValueWidth) {
    SystemAllocator allocator;
    struct WidthCase {
        Optional<PropertyGridValueWidth> width;
        float content = 0;
        float expected = 0;
    };

    const WidthCase cases[] = {
        {{}, GridValueContentWidth, PropertyGridDefaultValueWidth.min},
        {PropertyGridTextValueWidth, GridMediumContentWidth, GridMediumContentWidth},
        {PropertyGridTextValueWidth, GridWideContentWidth, PropertyGridTextValueWidth.max},
        {PropertyGridNumericValueWidth, GridMediumContentWidth, GridMediumContentWidth},
        {PropertyGridBoolValueWidth, GridValueContentWidth, GridValueContentWidth},
        {PropertyGridVectorValueWidth(3), GridValueContentWidth,
         PropertyGridVectorValueWidth(3).min},
        // 최소 > 최대(UE InstancedStruct 250·기본 125 꼴)는 최대를 무시한다.
        {PropertyGridValueWidth{250.0f, 125.0f}, GridValueContentWidth, 250.0f},
    };
    for (const WidthCase& entry : cases) {
        GridBench bench(allocator);
        bench.window = PropertyGridWideWindow;
        bench.source.locationWidth = entry.width;
        bench.source.locationContentWidth = entry.content;
        REQUIRE(bench.Make());
        bench.Frame(0);
        PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
        REQUIRE(location && location->ValueElement());
        const Element& limit = *location->ValueElement()->Parent()->Parent();
        const Element& cell = *limit.Parent();
        CHECK(limit.GetGeometry().size.x == entry.expected);
        CHECK(location->ValueElement()->GetGeometry().size.x == entry.expected);
        CHECK(GridElementLeft(limit) - GridElementLeft(cell) ==
              bench.grid->Spacing().valuePadding.x);
        CHECK(limit.GetGeometry().size.x < cell.GetGeometry().size.x);

        // 배열 머리는 170 이상이다(내용이 넓으면 내용 폭).
        PropertyGridPropertyRow* tags = bench.PropertyRow(TagsKey);
        REQUIRE(tags && tags->ValueElement());
        const Element& tagsLimit = *tags->ValueElement()->Parent()->Parent();
        CHECK(tagsLimit.GetGeometry().size.x ==
              math::Max(PropertyGridContainerValueWidth.min,
                        tags->ValueElement()->GetDesiredSize().x));

        // 원소 메뉴는 값 칸 제한 안에 든다(UE 필수 단추 — 값 부품이 그만큼 준다).
        REQUIRE(bench.grid->SetExpanded(TagsKey, true));
        bench.Frame(0);
        PropertyGridPropertyRow* element = bench.PropertyRow(SecondTagKey);
        REQUIRE(element && element->ValueElement());
        const Element& elementValue = *element->ValueElement();
        const Element& elementLimit = *elementValue.Parent()->Parent();
        CHECK(elementValue.GetGeometry().size.x < elementLimit.GetGeometry().size.x);
        CHECK(GridElementLeft(elementValue) + elementValue.GetGeometry().size.x <
              GridElementLeft(elementLimit) + elementLimit.GetGeometry().size.x);
        bench.app.Shutdown();
    }

    // 배열 머리에 원본이 0·0을 주면 170 아래로 준다(값 칸 제한이 하나 — 35.17절 5).
    GridBench content(allocator);
    content.window = PropertyGridWideWindow;
    content.source.tagsWidth = PropertyGridValueWidth{};
    REQUIRE(content.Make());
    content.Frame(0);
    PropertyGridPropertyRow* tags = content.PropertyRow(TagsKey);
    REQUIRE(tags && tags->ValueElement());
    const Element& tagsLimit = *tags->ValueElement()->Parent()->Parent();
    CHECK(tagsLimit.GetGeometry().size.x == tags->ValueElement()->GetDesiredSize().x);
    CHECK(tagsLimit.GetGeometry().size.x < PropertyGridContainerValueWidth.min);
    content.app.Shutdown();

    // 좁은 열: 값은 열 안 여백을 뺀 폭으로 준다(넘쳐 그리지 않는다).
    GridBench narrow(allocator);
    narrow.window = PropertyGridNarrowWindow;
    REQUIRE(narrow.Make());
    narrow.Frame(0);
    PropertyGridPropertyRow* location = narrow.PropertyRow(LocationKey);
    REQUIRE(location && location->ValueElement());
    const Element& limit = *location->ValueElement()->Parent()->Parent();
    const Element& cell = *limit.Parent();
    const Vec4 padding = narrow.grid->Spacing().valuePadding;
    CHECK(cell.GetGeometry().size.x - padding.x - padding.z < PropertyGridDefaultValueWidth.min);
    CHECK(limit.GetGeometry().size.x == cell.GetGeometry().size.x - padding.x - padding.z);
    narrow.app.Shutdown();

    // 좁은 열의 375 벡터 행도 열 폭으로 준다.
    GridBench vector(allocator);
    vector.window = PropertyGridNarrowWindow;
    vector.source.locationWidth = PropertyGridVectorValueWidth(3);
    REQUIRE(vector.Make());
    vector.Frame(0);
    PropertyGridPropertyRow* wide = vector.PropertyRow(LocationKey);
    REQUIRE(wide && wide->ValueElement());
    const Element& wideLimit = *wide->ValueElement()->Parent()->Parent();
    const Element& wideCell = *wideLimit.Parent();
    CHECK(wideLimit.GetGeometry().size.x == wideCell.GetGeometry().size.x - padding.x - padding.z);
    vector.app.Shutdown();
}

// 채우는 값 칸은 내용과 최대에 상관없이 열을 채우고, 좁은 열에서는 열 폭으로 준다(35.19절).
TEST(ToolElements_PropertyGridValueWidthFills) {
    SystemAllocator allocator;
    const float contents[] = {GridValueContentWidth, GridWideContentWidth};
    const Vec2 windows[] = {PropertyGridWideWindow, PropertyGridNarrowWindow};
    for (const float content : contents) {
        for (const Vec2 window : windows) {
            GridBench bench(allocator);
            bench.window = window;
            bench.source.locationWidth =
                PropertyGridValueWidth{.min = 200.0f, .max = 210.0f, .fills = true};
            bench.source.locationContentWidth = content;
            REQUIRE(bench.Make());
            bench.Frame(0);
            PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
            REQUIRE(location && location->ValueElement());
            const Element& limit = *location->ValueElement()->Parent()->Parent();
            const Element& cell = *limit.Parent();
            const Vec4 padding = bench.grid->Spacing().valuePadding;
            CHECK(limit.GetGeometry().size.x == cell.GetGeometry().size.x - padding.x - padding.z);
            CHECK(location->ValueElement()->GetGeometry().size.x == limit.GetGeometry().size.x);
            bench.app.Shutdown();
        }
    }
}

// 잘못된 값 칸 폭(음수 최소·NaN 최대)은 그 행 짓기가 실패한다(Error — NaN 최대도 "제한 없음"으로
// 받지 않는다, 35.17절 6).
TEST(ToolElements_PropertyGridValueWidthRejects) {
    SystemAllocator allocator;
    const PropertyGridValueWidth invalid[] = {
        {-1.0f, 0.0f},
        {125.0f, platform::PlatformMath::QuietNaN<float>()},
    };
    for (const PropertyGridValueWidth& width : invalid) {
        GridBench bench(allocator);
        bench.window = PropertyGridWideWindow;
        bench.source.locationWidth = width;
        REQUIRE(bench.Make());
        bench.Frame(0);
        PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
        CHECK(location == nullptr || location->ValueElement() == nullptr);
        bench.app.Shutdown();
    }
}

// 창 언어(Docs/Design/Localization 9.2c절 LZ2c3c2): 고정 문구(고급 행·행 메뉴)와 배열 머리의
// 원소 수(plural 서식)가 언어 전환을 따른다. 번역이 없는 행 이름은 원문 그대로다.
TEST(ToolElements_PropertyGridFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.app.SetTextContextProvider(&provider);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    Element* advanced = grid.RowElement(TransformKey | PropertyGridAdvancedKeyBit);
    Element* tags = grid.RowElement(TagsKey);
    REQUIRE(advanced && tags);
    CHECK(FindGridLabel(*advanced, "Advanced"));
    CHECK(FindGridLabel(*tags, "2 Array elements"));

    const CatalogEntry entries[] = {
        {CodeKeyTextId(PropertyGridAdvancedLabel.Key()),
         CodeTextSourceRevision(PropertyGridAdvancedLabel.Source()), "Erweitert"},
        {CodeKeyTextId(PropertyGridArrayCount.Key()),
         CodeTextSourceRevision(PropertyGridArrayCount.Source()),
         "{Count, plural, one {# Element} other {# Elemente}}"},
        // 행 메뉴 글자는 격자 안 상수라 키·원문을 그대로 적는다(PropertyGrid.cpp GridCollapseAll).
        {CodeKeyTextId("ToolElements.PropertyGrid.CollapseAll"),
         CodeTextSourceRevision("Collapse All"), "Alle einklappen"}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    bench.Frame(0);
    advanced = grid.RowElement(TransformKey | PropertyGridAdvancedKeyBit);
    tags = grid.RowElement(TagsKey);
    REQUIRE(advanced && tags);
    CHECK(FindGridLabel(*advanced, "Erweitert") && !FindGridLabel(*advanced, "Advanced"));
    CHECK(FindGridLabel(*tags, "2 Elemente"));
    CHECK(FindGridLabel(*tags, "Tags"));

    // 원소 수가 바뀌면 같은 서식의 one 갈래다.
    bench.source.tagCount = 1;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    tags = grid.RowElement(TagsKey);
    REQUIRE(tags);
    CHECK(FindGridLabel(*tags, "1 Element"));

    REQUIRE(grid.OpenRowMenu(TransformKey));
    bench.Frame(0);
    CHECK(bench.MenuEntry("Alle einklappen") && !bench.MenuEntry("Collapse All"));
    bench.app.Shutdown();
}

// 행 이름·툴팁은 Text라 창 언어를 따른다(Docs/Design/Localization 6.2절 "LZ5a3 구현 규칙"):
// 범주·속성 행 레이블과 접근성 이름이 번역 글자가 되고, 검색은 번역된 이름과 내부 이름으로
// 찾으며(원문 이름은 더 맞지 않는다), 이름 복사는 지금 언어로 푼 글자를 넣는다(내부 이름이 없으면
// 표시 이름). 툴팁 글도 그 언어다.
TEST(ToolElements_PropertyGridNamesFollowTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.app.SetTextContextProvider(&provider);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    Element* transform = grid.RowElement(TransformKey);
    REQUIRE(transform);
    CHECK(FindGridLabel(*transform, "Transform"));

    const CatalogEntry entries[] = {{CodeKeyTextId("Test.PropertyGrid.Transform"),
                                     CodeTextSourceRevision("Transform"), "Transformation"},
                                    {CodeKeyTextId("Test.PropertyGrid.Location"),
                                     CodeTextSourceRevision("Location"), "Position"},
                                    {CodeKeyTextId("Test.PropertyGrid.Rotation"),
                                     CodeTextSourceRevision("Rotation"), "Drehung"},
                                    {CodeKeyTextId("Test.PropertyGrid.LocationToolTip"),
                                     CodeTextSourceRevision("Where the component sits"),
                                     "Wo die Komponente sitzt"}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    bench.Frame(0);
    transform = grid.RowElement(TransformKey);
    Element* location = grid.RowElement(LocationKey);
    REQUIRE(transform && location);
    CHECK(FindGridLabel(*transform, "Transformation") && !FindGridLabel(*transform, "Transform"));
    CHECK(FindGridLabel(*location, "Position"));
    String accessible(allocator);
    REQUIRE(location->GetAccessibleText(accessible));
    CHECK(accessible.View() == "Position");

    // 툴팁은 열 때 그 창의 언어로 풀린다.
    Element* tipped = FindGridToolTipOwner(*location);
    REQUIRE(tipped);
    auto tip = tipped->MakeToolTip();
    REQUIRE(tip);
    REQUIRE(bench.root->TryAddChild(tip.Value()));
    bench.Frame(0);
    CHECK(FindGridLabel(*tip.Value(), "Wo die Komponente sitzt"));
    REQUIRE(bench.root->RemoveChild(*tip.Value()));
    bench.Frame(0);

    REQUIRE(grid.SetSearchText("dreh"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(RotationKey) && !grid.IsItemVisible(LocationKey));
    REQUIRE(grid.SetSearchText("rotation"));
    bench.Frame(0);
    CHECK(!grid.IsItemVisible(RotationKey));
    REQUIRE(grid.SetSearchText("RelativeLocation"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(LocationKey));
    REQUIRE(grid.SetSearchText(""));
    bench.Frame(0);

    REQUIRE(grid.OpenRowMenu(LocationKey));
    bench.Frame(0);
    REQUIRE(bench.MenuEntry("Copy Display Name"));
    bench.MenuEntry("Copy Display Name")->Invoke();
    CHECK(GridClipboard() == "Position");
    REQUIRE(grid.OpenRowMenu(RotationKey));
    bench.Frame(0);
    REQUIRE(bench.MenuEntry("Copy Internal Name"));
    bench.MenuEntry("Copy Internal Name")->Invoke();
    CHECK(GridClipboard() == "Drehung");
    bench.app.Shutdown();
}

// 검색 중 언어 전환(Docs/Design/Localization 6.2절 "LZ5a3 구현 규칙" LZ5a3a): 프레임 시작에 새
// 언어 이름으로 다시 걸러 옛 언어로 맞은 행이 남지 않고, 다시 바꾸면 돌아온다. 번역된 범주 이름은
// 강조를 지닌다(다시 셰이핑돼도 남는다).
TEST(ToolElements_PropertyGridSearchFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.app.SetTextContextProvider(&provider);
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    const CatalogEntry entries[] = {{CodeKeyTextId("Test.PropertyGrid.Transform"),
                                     CodeTextSourceRevision("Transform"), "Transformation"},
                                    {CodeKeyTextId("Test.PropertyGrid.Location"),
                                     CodeTextSourceRevision("Location"), "Position"}};
    const TextContextSnapshot german = MakeTestTextContext("de", Span<const CatalogEntry>(entries));
    provider.Set(german);
    bench.Frame(0);
    REQUIRE(grid.SetSearchText("posi"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(LocationKey));

    // 바뀐 언어는 배치 중에 알게 되고, 다시 거르기는 다음 프레임 시작이다.
    provider.Set(TextContextSnapshot::Source());
    bench.Frame(0);
    bench.Frame(0);
    CHECK(!grid.IsItemVisible(LocationKey));
    provider.Set(german);
    bench.Frame(0);
    bench.Frame(0);
    CHECK(grid.IsItemVisible(LocationKey));

    REQUIRE(grid.SetViewOptions({.showChildOnCategoryMatch = true}));
    REQUIRE(grid.SetSearchText("transf"));
    bench.Frame(0);
    Element* transform = grid.RowElement(TransformKey);
    REQUIRE(transform);
    const TextLabel* name = FindGridLabel(*transform, "Transformation");
    REQUIRE(name);
    CHECK(GridLabelHighlighted(*name));
    bench.app.Shutdown();
}

// 흐린 이름과 이름 아래 글이다(RocksStrata 29장 ST6d13). 글은 검색하지 않는다.
TEST(ToolElements_PropertyGridNameNotes) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.source.notedRows = true;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    bench.Frame(0);
    Element* shadow = grid.RowElement(CastShadowKey);
    Element* visible = grid.RowElement(VisibleKey);
    REQUIRE(shadow && visible);
    const TextLabel* name = FindGridLabel(*shadow, "Cast Shadow");
    const TextLabel* note = FindGridLabel(*shadow, "R: Near\nG: Far");
    const TextLabel* plain = FindGridLabel(*visible, "Visible");
    REQUIRE(name && note && plain);
    CHECK(name->GetColor() == ColorRef{ColorSource::SubduedForeground});
    CHECK(note->GetColor() == ColorRef{ColorSource::SubduedForeground});
    CHECK(plain->GetColor() == ColorRef::FromTheme(ThemeSlot::Foreground));
    CHECK(note->GetGeometry().render.Apply({}).y > name->GetGeometry().render.Apply({}).y);

    REQUIRE(grid.SetSearchText("near"));
    bench.Frame(0);
    CHECK(!grid.IsItemVisible(CastShadowKey));
    bench.app.Shutdown();
}

// 열 아래에 행 전체 폭으로 보이는 경고 줄이다(35.21절). 이름 아래 글보다 아래고 아이콘이 앞에 있다.
// 오류면 색이 다르다. 검색하지 않는다.
TEST(ToolElements_PropertyGridNameWarnings) {
    SystemAllocator allocator;
    constexpr bool Kinds[] = {false, true};
    for (const bool isError : Kinds) {
        GridBench bench(allocator);
        bench.source.notedRows = true;
        bench.source.warnedRows = true;
        bench.source.brokenRows = isError;
        REQUIRE(bench.Make());
        PropertyGrid& grid = *bench.grid;
        bench.Frame(0);
        Element* shadow = grid.RowElement(CastShadowKey);
        REQUIRE(shadow);
        const TextLabel* note = FindGridLabel(*shadow, "R: Near\nG: Far");
        const TextLabel* warning = FindGridLabel(*shadow, "Needs a light");
        REQUIRE(note && warning);
        CHECK(warning->GetColor() ==
              ColorRef::FromTheme(isError ? ThemeSlot::Error : ThemeSlot::Warning));
        CHECK(warning->GetGeometry().render.Apply({}).y > note->GetGeometry().render.Apply({}).y);
        const Element* icon = FindElementBefore(*shadow, *warning);
        REQUIRE(icon);
        CHECK(icon->GetGeometry().render.Apply({}).x + icon->GetGeometry().size.x <=
              warning->GetGeometry().render.Apply({}).x);

        REQUIRE(grid.SetSearchText("needs"));
        bench.Frame(0);
        CHECK(!grid.IsItemVisible(CastShadowKey));
        bench.app.Shutdown();
    }
}

// 행보다 긴 경고는 잘리지 않고 줄을 바꾼다. 행이 그만큼 높아져 다음 행과 겹치지 않고, 짧은 경고로
// 바뀌면 도로 낮아진다.
TEST(ToolElements_PropertyGridNameWarningWraps) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.source.warnedRows = true;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    bench.Frame(0);
    Element* shadow = grid.RowElement(CastShadowKey);
    REQUIRE(shadow);
    const float oneLine = shadow->GetGeometry().size.y;

    constexpr StringView Long =
        "This one needs a light in the level, and the light has to be allowed to move";
    static_assert(static_cast<float>(Long.ByteCount()) * GridGlyphAdvance >
                  PropertyGridTestWindow.x);
    bench.source.warningText = Long;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    bench.Frame(0);
    shadow = grid.RowElement(CastShadowKey);
    REQUIRE(shadow);
    const TextLabel* warning = FindGridLabel(*shadow, Long);
    REQUIRE(warning);
    CHECK(warning->Layout().Lines().Size() > 1);
    CHECK(shadow->GetGeometry().size.y > oneLine);
    const Geometry& label = warning->GetGeometry();
    const Geometry& row = shadow->GetGeometry();
    CHECK(label.size.y + 0.01f >= warning->ComputeDesiredSize(1).y);
    CHECK(label.render.Apply({}).y + label.size.y <= row.render.Apply({}).y + row.size.y);
    // 글은 행의 위아래 경계에 닿지 않는다.
    const TextLabel* name = FindGridLabel(*shadow, "Cast Shadow");
    REQUIRE(name);
    CHECK(name->GetGeometry().render.Apply({}).y >= row.render.Apply({}).y + 4);
    CHECK(label.render.Apply({}).y + label.size.y + 4 <= row.render.Apply({}).y + row.size.y);

    bench.source.warningText = "Needs a light";
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    bench.Frame(0);
    shadow = grid.RowElement(CastShadowKey);
    REQUIRE(shadow);
    CHECK(shadow->GetGeometry().size.y == oneLine);
    bench.app.Shutdown();
}

// 원본이 이름을 비운 행(기본 PropertyGridText — 무효 Text)도 빈 이름 label로 지어진다(Docs/Design/
// Localization 6.2절 "LZ5a3 구현 규칙"): 속성 행과 범주 행, 검색은 나머지 글자로 찾는다.
TEST(ToolElements_PropertyGridBuildsRowsWithoutNames) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.source.unnamedRows = true;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.SetExpanded(LightingKey, true));
    bench.Frame(0);
    Element* notes = grid.RowElement(NotesKey);
    Element* lighting = grid.RowElement(LightingKey);
    REQUIRE(notes && lighting);
    CHECK(FindGridLabel(*notes, "") && FindGridLabel(*lighting, ""));
    // 접근성 이름이 없으면 자식 글자를 잇는다(Element 기본 — 질의는 실패하지 않는다).
    String accessible(allocator);
    CHECK(notes->GetAccessibleText(accessible));

    REQUIRE(grid.SetSearchText("loc"));
    bench.Frame(0);
    CHECK(grid.IsItemVisible(LocationKey) && !grid.IsItemVisible(NotesKey));
    bench.app.Shutdown();
}

namespace property_grid_tests_file {

// element 가운데에 커서를 두고 툴팁이 뜰 때까지 기다린다. 떴는지를 돌려준다.
bool HoverForToolTip(GridBench& bench, const Element& element) noexcept {
    const Geometry& geometry = element.GetGeometry();
    const Vec2 at = geometry.render.Apply(geometry.size * 0.5f);
    if (!bench.app.RoutePointer({PointerEventType::Move, at})) {
        return false;
    }

    // 지연과 나타나는 시간을 넘긴 뒤, 붙은 툴팁을 한 번 더 배치한다.
    bench.Frame(bench.app.ToolTipDelay() + bench.app.ToolTipFade() + 0.1);
    bench.Frame(0.1);
    return bench.app.IsToolTipOpen(0);
}

} // namespace property_grid_tests_file

// 이름 위에 커서를 두면 도움말이 뜬다. 도움말이 없고 이름이 다 보이면 뜨지 않는다(35.20절).
TEST(ToolElements_PropertyGridNameToolTipOpensOnHover) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
    PropertyGridPropertyRow* rotation = bench.PropertyRow(RotationKey);
    REQUIRE(location && rotation && location->NameLabel() && rotation->NameLabel());
    REQUIRE(!location->NameLabel()->IsTruncated() && !rotation->NameLabel()->IsTruncated());
    CHECK(property_grid_tests_file::HoverForToolTip(bench, *location->NameLabel()));
    CHECK(FindGridLabel(*bench.app.GetRoot(), "Where the component sits"));
    CHECK(!property_grid_tests_file::HoverForToolTip(bench, *rotation->NameLabel()));
    bench.app.Shutdown();
}

// 이름이 칸보다 길어 줄어들면 툴팁 맨 위에 전체 이름이 있다. 도움말이 없으면 이름만이다(35.20절).
TEST(ToolElements_PropertyGridNameToolTipShowsTheWholeName) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.window.x = NarrowNameWindowWidth;
    REQUIRE(bench.Make());
    PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
    PropertyGridPropertyRow* rotation = bench.PropertyRow(RotationKey);
    REQUIRE(location && rotation && location->NameLabel() && rotation->NameLabel());
    REQUIRE(location->NameLabel()->IsTruncated() && rotation->NameLabel()->IsTruncated());
    CHECK(property_grid_tests_file::HoverForToolTip(bench, *location->NameLabel()));
    CHECK(FindGridLabel(*bench.app.GetRoot(), "Location\n\nWhere the component sits"));
    REQUIRE(property_grid_tests_file::HoverForToolTip(bench, *rotation->NameLabel()));
    // 행의 이름 말고 툴팁에도 같은 글이 있다.
    CHECK(CountGridLabels(*bench.app.GetRoot(), "Rotation") == 2);
    bench.app.Shutdown();
}

// 상태를 프레임마다 다시 적용해도 이름의 툴팁이 뜨고, 뜬 뒤에도 남는다. 도움말이 바뀌면 새 글이다
// (35.20절).
TEST(ToolElements_PropertyGridNameToolTipSurvivesStateUpdates) {
    SystemAllocator allocator;
    GridBench bench(allocator);
    REQUIRE(bench.Make());
    PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
    REQUIRE(location && location->NameLabel());
    const Geometry& geometry = location->NameLabel()->GetGeometry();
    REQUIRE(bench.app.RoutePointer(
        {PointerEventType::Move, geometry.render.Apply(geometry.size * 0.5f)}));
    constexpr double FrameSeconds = 1.0 / 60.0;
    // 지연과 나타나는 시간을 넉넉히 넘기는 프레임 수다.
    const auto frames = static_cast<uint32>(
        (bench.app.ToolTipDelay() + bench.app.ToolTipFade() + 0.2) / FrameSeconds);
    for (uint32 frame = 0; frame < frames; ++frame) {
        REQUIRE(bench.grid->UpdateItemStates());
        bench.Frame(FrameSeconds);
    }

    CHECK(bench.app.IsToolTipOpen(0));
    CHECK(FindGridLabel(*bench.app.GetRoot(), "Where the component sits"));
    REQUIRE(bench.grid->UpdateItemStates());
    bench.Frame(FrameSeconds);
    CHECK(bench.app.IsToolTipOpen(0));

    // 옛 글이 떠 있지 않게 닫고, 다시 올리면 새 글이다.
    bench.source.otherLocationHelp = true;
    REQUIRE(bench.grid->UpdateItemStates());
    bench.Frame(FrameSeconds);
    CHECK(!FindGridLabel(*bench.app.GetRoot(), "Where the component sits"));
    CHECK(property_grid_tests_file::HoverForToolTip(bench, *location->NameLabel()));
    CHECK(FindGridLabel(*bench.app.GetRoot(), "Where the light sits"));
    bench.app.Shutdown();
}

namespace property_grid_tests_file {

constexpr StringView RowWarning = "Needs a light";
// 모든 행이 경고를 달고도 화면에 드는 창이다.
constexpr Vec2 WarnedRowsWindow{420, 1600};
constexpr float RowTolerance = 0.01f;

Vec2 WindowTopLeft(const Element& element) noexcept {
    return element.GetGeometry().layout.Apply({});
}

Vec2 WindowBottomRight(const Element& element) noexcept {
    return element.GetGeometry().layout.Apply(element.GetGeometry().size);
}

bool SameEdge(float left, float right) noexcept {
    return math::Abs(left - right) <= RowTolerance;
}

// row 아래의 들여쓰기 띠를 위에서부터 out에 넣는다. 넣지 못하면 거짓이다.
bool CollectIndents(Element& row, Array<const PropertyGridRowIndent*>& out) noexcept {
    if (const auto* indent = ElementCast<PropertyGridRowIndent>(&row)) {
        return static_cast<bool>(out.TryPushBack(indent));
    }

    for (usize i = 0; i < row.ChildCount(); ++i) {
        if (!CollectIndents(*row.ChildAt(i), out)) {
            return false;
        }
    }

    return true;
}

} // namespace property_grid_tests_file

// 경고는 이름 칸이 아니라 행의 폭을 쓴다. 이름 칸보다 긴 단어가 끊기지 않고, 열 폭을 바꿔도 경고의
// 자리와 행의 높이가 그대로다(35.21절).
TEST(ToolElements_PropertyGridWarningUsesTheWholeRow) {
    using namespace property_grid_tests_file;
    SystemAllocator allocator;
    GridBench bench(allocator);
    constexpr StringView LongWord = "AnimationCompositionSlotGroupName";
    bench.source.warnedRows = true;
    bench.source.warningText = LongWord;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    bench.Frame(0);
    PropertyGridPropertyRow* shadow = bench.PropertyRow(CastShadowKey);
    REQUIRE(shadow && shadow->NameLabel() && shadow->Columns());
    const TextLabel* warning = FindGridLabel(*shadow, LongWord);
    REQUIRE(warning);
    const Element& nameCell = *shadow->NameLabel()->Parent();
    REQUIRE(static_cast<float>(LongWord.ByteCount()) * GridGlyphAdvance >
            nameCell.GetGeometry().size.x);
    CHECK(warning->Layout().Lines().Size() == 1);
    CHECK(WindowBottomRight(*warning).x > WindowBottomRight(nameCell).x);
    CHECK(WindowTopLeft(*warning).y >= WindowBottomRight(*shadow->Columns()).y);

    const Geometry before = warning->GetGeometry();
    const float rowHeight = shadow->GetGeometry().size.y;
    const float nameWidth = nameCell.GetGeometry().size.x;
    grid.Columns().SetValueRatio(0.85f);
    bench.Frame(0);
    bench.Frame(0);
    REQUIRE(bench.PropertyRow(CastShadowKey) == shadow);
    CHECK(nameCell.GetGeometry().size.x < nameWidth);
    CHECK(warning->GetGeometry() == before);
    CHECK(shadow->GetGeometry().size.y == rowHeight);
    bench.app.Shutdown();
}

// 아이콘은 이름이 시작하는 자리에서 시작한다. 깊은 행과 편집 조건 체크 상자가 있는 행도 같다.
// 들여쓰기 띠는 경고 줄까지 끊기지 않는다(35.21절).
TEST(ToolElements_PropertyGridWarningAlignsWithTheName) {
    using namespace property_grid_tests_file;
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.window = WarnedRowsWindow;
    bench.source.warnsEveryRow = true;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.SetExpanded(LightingKey, true));
    REQUIRE(grid.SetExpanded(ShadowsGroupKey, true));
    bench.Frame(0);
    bench.Frame(0);
    constexpr uint64 Keys[] = {LocationKey, NotesKey, SoftnessKey};
    for (const uint64 key : Keys) {
        PropertyGridPropertyRow* row = bench.PropertyRow(key);
        REQUIRE(row && row->NameLabel());
        const TextLabel* warning = FindGridLabel(*row, RowWarning);
        REQUIRE(warning);
        const Element* icon = FindElementBefore(*row, *warning);
        REQUIRE(icon);
        CHECK(SameEdge(WindowTopLeft(*icon).x, WindowTopLeft(*row->NameLabel()).x));
    }

    CHECK(bench.PropertyRow(NotesKey)->EditCondition());
    PropertyGridPropertyRow* deep = bench.PropertyRow(SoftnessKey);
    Array<const PropertyGridRowIndent*> indents(allocator);
    REQUIRE(CollectIndents(*deep, indents));
    REQUIRE(indents.Size() == 2);
    CHECK(indents[0]->GetGeometry().size.x > 0);
    CHECK(indents[0]->GetGeometry().size.x == indents[1]->GetGeometry().size.x);
    CHECK(!indents[0]->IsContinued() && indents[1]->IsContinued());
    CHECK(SameEdge(WindowTopLeft(*indents[0]).x, WindowTopLeft(*indents[1]).x));
    CHECK(SameEdge(WindowTopLeft(*indents[0]).y, WindowTopLeft(*deep).y));
    CHECK(SameEdge(WindowBottomRight(*indents[0]).y, WindowTopLeft(*indents[1]).y));
    CHECK(SameEdge(WindowBottomRight(*indents[1]).y,
                   WindowBottomRight(*deep).y - PropertyGridRowSeparator));
    bench.app.Shutdown();
}

// 배열 원소, 원본이 이름 칸을 만든 행, 한 행 전체를 쓰는 행도 내용 아래에 경고를 보인다. 열 부분의
// 높이는 경고가 없을 때와 같다. 범주에는 없다(35.21절).
TEST(ToolElements_PropertyGridWarningShowsOnEveryRowShape) {
    using namespace property_grid_tests_file;
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.window = WarnedRowsWindow;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.SetExpanded(TagsKey, true));
    REQUIRE(grid.SetExpanded(LightingKey, true));
    REQUIRE(grid.SetExpanded(ShadowsGroupKey, true));
    bench.Frame(0);
    constexpr uint64 ColumnKeys[] = {LocationKey, NotesKey, FirstTagKey, CastShadowKey};
    float heights[] = {0, 0, 0, 0};
    for (usize i = 0; i < 4; ++i) {
        PropertyGridPropertyRow* row = bench.PropertyRow(ColumnKeys[i]);
        REQUIRE(row && row->Columns());
        heights[i] = row->Columns()->GetGeometry().size.y;
    }

    bench.source.warnsEveryRow = true;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    bench.Frame(0);
    for (usize i = 0; i < 4; ++i) {
        PropertyGridPropertyRow* row = bench.PropertyRow(ColumnKeys[i]);
        REQUIRE(row && row->Columns());
        const TextLabel* warning = FindGridLabel(*row, RowWarning);
        REQUIRE(warning);
        CHECK(row->Columns()->GetGeometry().size.y == heights[i]);
        CHECK(WindowTopLeft(*warning).y >= WindowBottomRight(*row->Columns()).y);
        CHECK(WindowBottomRight(*warning).y < WindowBottomRight(*row).y);
    }

    REQUIRE(bench.source.customName);
    Element* bias = grid.RowElement(BiasKey);
    REQUIRE(bias && bench.source.wholeRow);
    const TextLabel* warning = FindGridLabel(*bias, RowWarning);
    REQUIRE(warning);
    const Element* icon = FindElementBefore(*bias, *warning);
    REQUIRE(icon);
    CHECK(SameEdge(WindowTopLeft(*icon).x, WindowTopLeft(*bench.source.wholeRow).x));
    CHECK(WindowTopLeft(*warning).y >= WindowBottomRight(*bench.source.wholeRow).y);

    Element* category = grid.RowElement(TransformKey);
    REQUIRE(category);
    CHECK(!FindGridLabel(*category, RowWarning));

    // 경고가 없어지면 같은 행이 도로 낮아지고 줄이 남지 않는다.
    bench.source.warnsEveryRow = false;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    bench.Frame(0);
    PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
    REQUIRE(location);
    CHECK(!FindGridLabel(*location, RowWarning));
    CHECK(location->GetGeometry().size.y == heights[0] + PropertyGridRowSeparator);
    bench.app.Shutdown();
}

// 경고 줄은 행의 상태와 입력을 따른다: 꺼진 행에서 이름처럼 흐리고 들여쓰기 띠는 그대로다. 그
// 위에서 이름의 툴팁과 행 메뉴가 열린다(35.21절).
TEST(ToolElements_PropertyGridWarningFollowsTheRow) {
    using namespace property_grid_tests_file;
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.window = WarnedRowsWindow;
    bench.source.warnsEveryRow = true;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    bench.Frame(0);
    constexpr bool States[] = {false, true};
    for (const bool enabled : States) {
        bench.source.notesEnabled = enabled;
        REQUIRE(grid.UpdateItemStates());
        bench.Frame(0);
        PropertyGridPropertyRow* notes = bench.PropertyRow(NotesKey);
        REQUIRE(notes && notes->NameLabel());
        const TextLabel* warning = FindGridLabel(*notes, RowWarning);
        REQUIRE(warning);
        const Element* icon = FindElementBefore(*notes, *warning);
        REQUIRE(icon);
        const float name = notes->NameLabel()->GetRenderOpacity();
        CHECK((name == 1.0f) == enabled);
        CHECK(warning->GetRenderOpacity() == name && icon->GetRenderOpacity() == name);
        CHECK(warning->Parent()->GetRenderOpacity() == 1.0f);
    }

    PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
    REQUIRE(location);
    const TextLabel* warning = FindGridLabel(*location, RowWarning);
    REQUIRE(warning);
    CHECK(HoverForToolTip(bench, *warning));
    CHECK(FindGridLabel(*bench.app.GetRoot(), "Where the component sits"));

    REQUIRE(grid.RowMenu());
    const Geometry& geometry = warning->GetGeometry();
    bench.Click(geometry.render.Apply(geometry.size * 0.5f), input::MouseButton::Right);
    bench.Frame(0);
    CHECK(grid.RowMenu()->IsOpen() && bench.MenuEntry("Copy Display Name"));
    bench.app.Shutdown();
}

// 접으면 경고 줄도 행과 함께 없어지고 아래 행이 올라온다. 다시 펴면 같은 높이로 하나씩만 돌아온다.
// 접힌 동안 경고가 없어졌으면 다시 쓴 행에 옛 글이 남지 않는다(35.21절).
TEST(ToolElements_PropertyGridWarningFollowsCollapsing) {
    using namespace property_grid_tests_file;
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.window = WarnedRowsWindow;
    bench.source.warnsEveryRow = true;
    bench.source.warningText =
        "This one needs a light in the level, and the light has to be allowed to move";
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    REQUIRE(grid.SetExpanded(TagsKey, true));
    bench.Frame(0);
    bench.Frame(0);
    constexpr uint64 Keys[] = {LocationKey, NotesKey, TagsKey, FirstTagKey, CastShadowKey};
    float heights[] = {0, 0, 0, 0, 0};
    for (usize i = 0; i < 5; ++i) {
        PropertyGridPropertyRow* row = bench.PropertyRow(Keys[i]);
        REQUIRE(row);
        const TextLabel* warning = FindGridLabel(*row, bench.source.warningText);
        REQUIRE(warning);
        REQUIRE(warning->Layout().Lines().Size() > 1);
        heights[i] = row->GetGeometry().size.y;
    }

    Element* rendering = grid.RowElement(RenderingKey);
    REQUIRE(rendering);
    const float renderingTop = WindowTopLeft(*rendering).y;

    // 묶음을 접어도 묶음 자신의 경고는 남는다.
    REQUIRE(grid.SetExpanded(TagsKey, false));
    REQUIRE(grid.SetExpanded(TransformKey, false));
    bench.Frame(0);
    bench.Frame(0);
    CHECK(!grid.IsItemVisible(LocationKey) && !grid.IsItemVisible(FirstTagKey));
    Element* transform = grid.RowElement(TransformKey);
    rendering = grid.RowElement(RenderingKey);
    PropertyGridPropertyRow* tags = bench.PropertyRow(TagsKey);
    REQUIRE(transform && rendering && tags);
    CHECK(SameEdge(WindowTopLeft(*rendering).y, WindowBottomRight(*transform).y));
    CHECK(CountGridLabels(*tags, bench.source.warningText) == 1);
    CHECK(tags->GetGeometry().size.y == heights[2]);

    REQUIRE(grid.SetExpanded(TransformKey, true));
    REQUIRE(grid.SetExpanded(TagsKey, true));
    bench.Frame(0);
    bench.Frame(0);
    for (usize i = 0; i < 5; ++i) {
        PropertyGridPropertyRow* row = bench.PropertyRow(Keys[i]);
        REQUIRE(row && row->Columns());
        const TextLabel* warning = FindGridLabel(*row, bench.source.warningText);
        REQUIRE(warning);
        CHECK(CountGridLabels(*row, bench.source.warningText) == 1);
        CHECK(row->GetGeometry().size.y == heights[i]);
        CHECK(WindowTopLeft(*warning).y >= WindowBottomRight(*row->Columns()).y);
    }

    rendering = grid.RowElement(RenderingKey);
    REQUIRE(rendering);
    CHECK(SameEdge(WindowTopLeft(*rendering).y, renderingTop));

    REQUIRE(grid.SetExpanded(TransformKey, false));
    bench.Frame(0);
    bench.source.warnsEveryRow = false;
    REQUIRE(grid.Refresh());
    bench.Frame(0);
    REQUIRE(grid.SetExpanded(TransformKey, true));
    bench.Frame(0);
    bench.Frame(0);
    PropertyGridPropertyRow* location = bench.PropertyRow(LocationKey);
    REQUIRE(location && location->Columns());
    CHECK(CountGridLabels(*bench.root, bench.source.warningText) == 0);
    CHECK(location->GetGeometry().size.y ==
          location->Columns()->GetGeometry().size.y + PropertyGridRowSeparator);
    bench.app.Shutdown();
}

// 여러 대상의 값이 갈린 행도 경고를 이름에 맞춰 열 아래에 보인다. 편집 조건이 갈린 행은 편집할 수
// 있으므로 경고도 흐리지 않고, 값을 하나로 맞춰도 그대로다(35.12·35.21절).
TEST(ToolElements_PropertyGridWarningShowsWithMixedValues) {
    using namespace property_grid_tests_file;
    SystemAllocator allocator;
    GridBench bench(allocator);
    bench.window = WarnedRowsWindow;
    bench.source.warnsEveryRow = true;
    bench.source.notesMixed = true;
    bench.source.tagsMixed = true;
    REQUIRE(bench.Make());
    PropertyGrid& grid = *bench.grid;
    bench.Frame(0);
    bench.Frame(0);
    PropertyGridPropertyRow* tags = bench.PropertyRow(TagsKey);
    REQUIRE(tags);
    CHECK(FindGridLabel(*tags, "Multiple Values"));
    constexpr uint64 Keys[] = {NotesKey, TagsKey};
    for (const uint64 key : Keys) {
        PropertyGridPropertyRow* row = bench.PropertyRow(key);
        REQUIRE(row && row->NameLabel() && row->Columns());
        const TextLabel* warning = FindGridLabel(*row, RowWarning);
        REQUIRE(warning);
        const Element* icon = FindElementBefore(*row, *warning);
        REQUIRE(icon);
        CHECK(CountGridLabels(*row, RowWarning) == 1);
        CHECK(warning->GetRenderOpacity() == 1.0f && icon->GetRenderOpacity() == 1.0f);
        CHECK(SameEdge(WindowTopLeft(*icon).x, WindowTopLeft(*row->NameLabel()).x));
        CHECK(WindowTopLeft(*warning).y >= WindowBottomRight(*row->Columns()).y);
    }

    PropertyGridPropertyRow* notes = bench.PropertyRow(NotesKey);
    REQUIRE(notes && notes->EditCondition());
    CHECK(notes->EditCondition()->GetState() == CheckState::Indeterminate);
    const float height = notes->GetGeometry().size.y;
    bench.ClickElement(*notes->EditCondition());
    REQUIRE(grid.UpdateItemStates());
    bench.Frame(0);
    notes = bench.PropertyRow(NotesKey);
    REQUIRE(notes && notes->EditCondition());
    CHECK(notes->EditCondition()->GetState() == CheckState::Checked);
    const TextLabel* warning = FindGridLabel(*notes, RowWarning);
    REQUIRE(warning);
    CHECK(warning->GetRenderOpacity() == 1.0f);
    CHECK(notes->GetGeometry().size.y == height);
    bench.app.Shutdown();
}

} // namespace rocks::ui
