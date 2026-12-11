#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ColorPickerStyle.h>
#include <UiFramework/Application/Platform.h>
#include <ToolElements/Colors/ColorThemeEntryKind.h>

namespace rocks::ui {

class Button;
class ColorBlock;
class ColorDragOperation;
class ColorThemeStore;
class Image;
class MenuAnchor;
class TextEntryPopup;
class TextLabel;
class TextShaper;

// 테마 막대 모양 값이다(Docs/Design/UiToolkit 25.7·25.11절 — UE SThemeColorBlocksBar: 16열, 칸 24,
// 견본 22(MultipleValuesBackground 테두리 1), 콤보 앞 두 칸, 아이콘 16). 칸 사이·견본 반경·여백은
// 활성 "ColorPicker" 항목이다(42.7절 UWS4b2 — 기본 칸 사이 2).
inline constexpr usize ThemeBarColumns = 16;
inline constexpr float ThemeBarCellSize = 24.0f;
inline constexpr float ThemeBarSwatchInset = 1.0f;
inline constexpr usize ThemeBarComboCells = 2;
inline constexpr Vec2 ThemeBarIconSize{16.0f, 16.0f};
// 툴팁 큰 견본 크기다(UE SThemeColorBlock 툴팁 110×110).
inline constexpr Vec2 ThemeBarToolTipSwatchSize{110.0f, 110.0f};

// 색 테마 막대다(Docs/Design/UiToolkit 25.7절 — UE SThemeColorBlocksBar + SColorThemesViewer).
// 16열 격자에 테마 콤보(앞 두 칸), "+" 버튼(지금 테마일 때 셋째 칸 — 지금 색을 맨 앞에 더함), 지금
// 테마(또는 최근 색)의 견본을 차례로 놓는다. 빈 테마면 "No Colors Added Yet"을 보인다. 견본을
// 누르고 놓으면 고름 콜백(HSV), 오른쪽 클릭은 "Set Label…"·"Move to Front"·"Delete" 메뉴(테마일 때
// — 최근 색은 메뉴가 없다), 올리면 큰 견본·레이블·RGB·HSV(·A) 툴팁이다. 테마 콤보 메뉴는 Recents,
// 저장한 테마(라디오), "Create New Theme", "Edit Current Theme"(Rename·Duplicate·Delete)다. 이름·
// 레이블은 입력 팝업(TextEntryPopup)으로 받는다. 저장소 바뀜을 구독해 늘 다시 그린다.
// 테마 견본은 끌어 옮긴다(Docs/Design/UiToolkit 29.6절 — UE SThemeColorBlocksBar): 끌기 시작 때 그
// 자리에서 빠지고, 막대 위에서는 놓을 칸이 비고(자리 표시), 막대에 놓으면 그 칸에 들어가며, 막대
// 밖·"+" 칸에 놓으면 지워진다(UE 휴지통). 취소(Escape 등)는 원래 자리로 되돌린다(UE는 잃는다).
// 막대는 다른 곳에서 끈 색(ColorDragOperation)도 받는다. 최근 색은 끌지도 받지도 않는다.
//
// 저장소는 막대보다 오래 살아야 한다(막대 소멸자가 구독을 끊는다).
//
// 사용 예(선택기 안):
//   auto bar = SharedPtr<ColorThemeBar>::TryMake(allocator, allocator, shaper, platform);
//   (void)bar.Value()->Initialize({.store = &themes, .fontSize = 13,
//       .onSelect = Delegate<void(LinearColor)>::CreateLambda([&](LinearColor hsv) noexcept { ...
//       }), .getActiveColor = Delegate<LinearColor()>::CreateLambda([&]() noexcept { return hsv;
//       })});
class ROCKS_TOOLELEMENTS_API ColorThemeBar final : public Element {
    ROCKS_UI_ELEMENT(ColorThemeBar, Element)

public:
    struct Args {
        ColorThemeStore* store = nullptr;
        // 알파를 쓸지다(견본 알파 배경·분할 표시, 툴팁 A 줄 — UE bUseAlpha).
        bool useAlpha = true;
        // sRGB 미리보기다(견본 표시만 — 선택기 설정과 같다).
        bool srgbPreview = false;
        float fontSize = 0;
        // 견본을 골랐다(HSV).
        Delegate<void(LinearColor)> onSelect{};
        // "+" 버튼이 더할 지금 색(HSV)이다(UE OnGetActiveColor).
        Delegate<LinearColor()> getActiveColor{};
    };

    ColorThemeBar(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~ColorThemeBar() noexcept override;

    // 자식을 만들고 저장소를 구독한다. 한 번만 부른다(AlreadyExists). 저장소가 없거나 글꼴 크기가
    // 양의 유한수가 아니면 InvalidArgument, 만들기 실패는 그 오류다.
    Result<void> Initialize(Args&& args) noexcept;
    void SetSrgbPreview(bool preview) noexcept;
    // 저장소를 다시 읽어 견본·버튼을 맞춘다(구독이 부른다).
    Result<void> Refresh() noexcept;

    // 시험·선택기: 보이는 견본 수·견본, "+" 버튼, 테마 콤보, 견본 칸(로컬 좌표), 지금 입력 팝업.
    usize SwatchCount() const noexcept;
    ColorBlock* Swatch(usize index) const noexcept;
    Button* AddButton() const noexcept;
    MenuAnchor* ThemeCombo() const noexcept;
    Box2<float> SwatchBounds(usize index) const noexcept;
    // 칸 간격(칸 24 + 테마 칸 사이)이다(시험·갤러리).
    float Pitch() const noexcept;
    TextEntryPopup* EntryPopup() const noexcept;
    bool IsSwatchMenuOpen() const noexcept;
    // 견본 오른쪽 클릭 메뉴·이름 바꾸기·레이블 입력을 연다(시험·메뉴 항목). 최근 색이거나 범위
    // 밖이면 InvalidArgument다.
    Result<void> OpenSwatchMenu(usize index, Vec2 local) noexcept;
    Result<void> BeginRenameTheme() noexcept;
    Result<void> BeginSetLabel(usize index) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 userId,
                              uint32 pointerId) noexcept override;
    PointerReply OnDragDetected(const PointerEvent& event) noexcept override;
    void OnDragEnter(const DragEvent& event) noexcept override;
    void OnDragLeave(const DragEvent& event) noexcept override;
    DragOverReply OnDragOver(const DragEvent& event) noexcept override;
    bool OnDrop(const DragEvent& event) noexcept override;
    // 끌기 중 놓을 견본 자리다(시험 — 없으면 비어 있다).
    Optional<usize> DropPlaceholder() const noexcept;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    Result<SharedPtr<TextLabel>> MakeLabel(const Text& text, float fontSize) noexcept;
    Result<SharedPtr<Image>> MakeIcon(VectorImageKey icon) noexcept;
    Result<SharedPtr<MenuAnchor>> MakeHiddenAnchor() noexcept;
    Result<void> BuildCombo() noexcept;
    Result<void> BuildAddButton() noexcept;
    Result<SharedPtr<Element>> MakeThemeMenu() noexcept;
    Result<SharedPtr<Element>> MakeSwatchMenu() noexcept;
    Result<SharedPtr<Element>> MakeEntryPopup() noexcept;
    Result<SharedPtr<Element>> MakeSwatchToolTip(usize index) noexcept;
    Result<void> OpenEntry(ColorThemeEntryKind kind, usize index, Vec2 local) noexcept;
    void CommitEntry(StringView text) noexcept;
    void SelectTheme(Optional<usize> theme) noexcept;
    void CreateTheme() noexcept;
    void DuplicateTheme() noexcept;
    void DeleteTheme() noexcept;
    void AddActiveColor() noexcept;
    void Report(StringView action, ErrorCode error) const noexcept;
    // 보이는 색(HSV)과 레이블이다(최근 색은 레이블이 없다).
    LinearColor ShownColor(usize index) const noexcept;
    StringView ShownLabel(usize index) const noexcept;
    usize ShownCount() const noexcept;
    // 첫 견본 칸 번호(콤보 두 칸 + 테마면 "+" 한 칸)와 칸의 왼쪽 위다.
    usize FirstSwatchCell() const noexcept;
    Vec2 CellOrigin(usize cell) const noexcept;
    Optional<usize> SwatchAt(Vec2 position) const noexcept;
    // 견본 index의 칸 번호다(놓을 자리 표시 뒤 견본은 한 칸 밀린다).
    usize SwatchCell(usize index) const noexcept;
    void SetPlaceholder(Optional<usize> placeholder) noexcept;
    // 이 막대에서 시작한 끌기가 끝났다(취소면 원래 자리로 되돌린다).
    void FinishDrag(DragEndReason reason) noexcept;
    void ApplyButtonStyles() noexcept;
    // 테마 칸 값(견본 반경·콤보와 "+" 여백)을 다시 넣는다(실패하면 경고).
    void ApplyThemeMetrics() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    bool initialized_ = false;
    ColorThemeStore* store_ = nullptr;
    DelegateHandle subscription_{};
    bool useAlpha_ = true;
    bool srgbPreview_ = false;
    ColorPickerStyle style_;
    Delegate<void(LinearColor)> select_;
    Delegate<LinearColor()> activeColor_;

    SharedPtr<MenuAnchor> combo_;
    SharedPtr<Image> comboIcon_;
    SharedPtr<Button> addButton_;
    SharedPtr<TextLabel> emptyLabel_;
    Array<SharedPtr<ColorBlock>> swatches_;
    // 보이지 않는 크기 0 anchor다(오른쪽 클릭 메뉴·입력 팝업 자리).
    SharedPtr<MenuAnchor> contextAnchor_;
    SharedPtr<MenuAnchor> entryAnchor_;
    WeakPtr<TextEntryPopup> entryPopup_;
    usize menuSwatch_ = 0;
    ColorThemeEntryKind entryKind_ = ColorThemeEntryKind::RenameTheme;
    usize entryIndex_ = 0;
    Optional<usize> pressedSwatch_{};
    input::MouseButton pressedButton_ = input::MouseButton::Left;
    // 끌기 중 놓을 견본 자리(0..견본 수)다.
    Optional<usize> placeholder_{};
    // 이 막대에서 시작한 끌기와 그 원래 자리다(취소 되돌리기).
    SharedPtr<ColorDragOperation> drag_;
    // 원래 테마는 이름으로 찾는다(끌기 중 앞 테마가 지워지면 번호가 바뀐다 — 이름은 겹치지 않는다).
    String dragTheme_;
    usize dragIndex_ = 0;
    // 자리 표시를 만든 끌기 사용자다(그 끌기가 끝났는데 Leave를 못 받았으면 배치 때 지운다).
    uint32 placeholderUser_ = 0;
};

} // namespace rocks::ui
