#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ColorPickerStyle.h>
#include <UiCore/Styles/ComboBoxStyle.h>
#include <ToolElements/Colors/ColorPaletteChoice.h>
#include <ToolElements/Colors/ColorPaletteEntry.h>

namespace rocks::ui {

class ColorBlock;
class ColorThemeStore;
class TextLabel;
class TextShaper;

// 펼침 격자 모양 값이다(Docs/Design/UiToolkit 25.9·25.11절 — 8열, 견본 20). 여백·간격·견본 반경은
// 테마 칸이다(`ColorPickerStyle::palette*` — 42.7절 UWS4b1, 기본 칸 24·여백 8·머리글 아래 4·묶음
// 사이 6·반경 2). 글자 찾기는 1초 쉬면 새로 시작한다.
inline constexpr usize PaletteColumns = 8;
inline constexpr float PaletteSwatchSize = 20.0f;
inline constexpr double PaletteSearchResetSeconds = 1.0;

// 정해진 색 콤보의 펼침 내용이다(Docs/Design/UiToolkit 25.9절 — Rocks 추가). 묶음별 격자(머리글 +
// 8열 견본): Accent·Status·Base·User 테마 slot(내부용 slot은 보이지 않는다), 앱 팔레트(묶음 이름
// 순서대로), 최근 색(저장소가 있고 비어 있지 않을 때), 마지막 줄 "More...". 견본 툴팁은 이름과
// 16진(sRGB)이다.
//
// 키보드: 방향키 = 격자 이동(위·아래는 가장 가까운 열의 앞·뒤 줄, 묶음을 넘는다), Enter·Space =
// 고르기, 글자 = 이름 찾기(대소문자 무시 앞부분 일치, 지금 칸 다음부터 — UE 메뉴 글자 점프), Esc는
// 메뉴 층이 닫는다. 포인터: 올림 강조, 누르고 같은 칸에서 놓으면 고르기. 고름·"More..."는 콜백으로
// 알리고 닫기는 콤보가 한다.
class ROCKS_TOOLELEMENTS_API ColorPaletteGrid final : public Element {
    ROCKS_UI_ELEMENT(ColorPaletteGrid, Element)

public:
    struct Args {
        // 테마 slot 색을 풀 테마다(없으면 InvalidArgument). 만들 때 한 번 읽는다.
        const ThemeColors* theme = nullptr;
        Span<const ColorPaletteEntry> palette{};
        ColorThemeStore* themes = nullptr;
        bool useAlpha = true;
        float fontSize = 0;
        // 처음 강조할 칸(지금 값과 같은 출처·번호)이다.
        Optional<ColorPaletteChoice> current{};
        Delegate<void(const ColorPaletteChoice&)> onChosen{};
        Delegate<void()> onMore{};
    };

    ColorPaletteGrid(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~ColorPaletteGrid() noexcept override;

    // 묶음·칸을 만든다. 한 번만 부른다(AlreadyExists). 테마가 없거나 글꼴 크기가 양의 유한수가
    // 아니면 InvalidArgument, 만들기 실패는 그 오류다.
    Result<void> Initialize(Args&& args) noexcept;

    // 시험: 칸 수("More..." 포함 — 마지막 칸), 칸 이름·고름 결과·자리(로컬), 키보드 강조 칸, 묶음
    // 수, 묶음의 첫 칸 번호(범위 밖이면 CellCount()).
    usize CellCount() const noexcept;
    StringView CellName(usize index) const noexcept;
    ColorPaletteChoice CellChoice(usize index) const noexcept;
    Box2<float> CellBounds(usize index) const noexcept;
    usize Highlighted() const noexcept;
    usize SectionCount() const noexcept;
    usize SectionFirst(usize section) const noexcept;

    bool SupportsKeyboardFocus() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 userId,
                              uint32 pointerId) noexcept override;

private:
    struct Cell {
        explicit Cell(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        ColorPaletteChoice choice{};
        bool more = false;
        Vec2 origin{};
    };

    struct Section {
        SharedPtr<TextLabel> label;
        Vec2 origin{};
        // 이 묶음의 첫 칸 번호다(칸은 다음 묶음의 첫 칸 또는 "More..." 앞까지).
        usize first = 0;
    };

    void ApplyStyles(const UiHostServices& host) noexcept override;
    Result<void> AddSection(const Text& heading) noexcept;
    Result<void> AddCell(StringView name, const ColorPaletteChoice& choice) noexcept;
    Result<void> AddSlots(const Text& heading, Span<const ThemeSlot> slots,
                          const ThemeColors& theme) noexcept;
    Result<SharedPtr<Element>> MakeCellToolTip(usize index) noexcept;
    void LayoutCells() noexcept;
    // 칸 간격(견본 + 견본 사이)과 견본 반경이다(테마 칸).
    float Pitch() const noexcept;
    Vec4 SwatchRadii() const noexcept;
    Optional<usize> CellAt(Vec2 position) const noexcept;
    void SetHighlight(usize index) noexcept;
    void MoveHighlight(int32 columns, int32 rows) noexcept;
    bool FindByText(char32_t codePoint) noexcept;
    void Choose(usize index) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    float fontSize_ = 0;
    bool initialized_ = false;
    bool useAlpha_ = true;
    ColorPickerStyle style_;
    ComboBoxStyle comboStyle_;
    Array<Cell> cells_;
    Array<Section> sections_;
    // 견본 칸마다 하나다("More..."는 없다 — 그 칸은 moreLabel_).
    Array<SharedPtr<ColorBlock>> blocks_;
    SharedPtr<TextLabel> moreLabel_;
    Vec2 size_{};
    usize highlight_ = 0;
    Optional<usize> hovered_{};
    Optional<usize> pressed_{};
    String search_;
    double lastSearch_ = 0;
    Delegate<void(const ColorPaletteChoice&)> chosen_;
    Delegate<void()> more_;
};

} // namespace rocks::ui
