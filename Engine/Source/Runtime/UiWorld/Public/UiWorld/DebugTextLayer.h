#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiWorld/DebugTextView.h>
#include <World/Debug/DebugText.h>
#include <World/Debug/DebugTextBatch.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// 월드의 디버그 글자를 화면 하나에 그리는 Element다(Docs/Design/EngineRuntime 45.3절 — UE
// AHUD::DrawDebugTextList). 게임 화면을 모르므로 편집 화면도 그대로 쓴다. 포인터 입력은 받지
// 않는다.
//
// 사용 예(호스트, 프레임마다):
//   for (화면마다) {
//       texts.DrawSources(&debugView);
//       (void)layer.Show(view, texts.Texts(), texts.SourceBatch());
//   }
//   texts.NoteShown();   // 모든 화면 뒤에 한 번
//
// Show는 받은 글을 그 자리에서 레이블로 옮긴다. 부른 뒤에는 목록과 batch를 바꿔도 된다. 그 프레임의
// 배치보다 먼저 부른다. 배치와 그리기 사이에 부르면 한 프레임 동안 앞 자리에 그려진다.
class ROCKS_UIWORLD_API DebugTextLayer final : public Element {
    ROCKS_UI_ELEMENT(DebugTextLayer, Element)

public:
    // 쓰지 않는 레이블을 이만큼 남긴다.
    static constexpr usize SpareLabels = 64;
    // 셰이핑하는 글꼴 크기의 상한이다. 넘는 글자는 InvalidArgument로 빠진다.
    static constexpr float MaxFontSize = 1000.0f;

    // 지금 그리는 글자 하나다. label은 다음 Show나 Clear까지 유효하다.
    struct Item {
        const TextLabel* label = nullptr;
        // 왼쪽 위 자리다(Element 좌표).
        Vec2 position{};
        LinearColor color{};
        bool operator==(const Item&) const noexcept = default;
    };

    // 글자 아래에 칠하는 사각형 하나다(줄의 바탕과 막대).
    struct Fill {
        // 왼쪽 위 자리와 크기다(Element 좌표).
        Vec2 position{};
        Vec2 size{};
        LinearColor color{};
        bool operator==(const Fill&) const noexcept = default;
    };

    explicit DebugTextLayer(Allocator& allocator) noexcept;
    ~DebugTextLayer() noexcept override;

    // 글꼴 서비스다. 바꾸면 보이던 글자를 모두 지운다. null이면 Show가 NotReady다.
    void SetTextShaper(SharedPtr<TextShaper> shaper) noexcept;

    // 글자의 글꼴과 typeface다(처음은 셰이퍼 기본 글꼴의 Regular). 크기는 쓰지 않는다. 글자마다의
    // 배율과 DebugTextView::textScale이 정한다. 셰이핑이 달라지는 지정으로 바꾸면 보이던 글자를
    // 모두 지운다. 게임은 EngineFontStyle(EngineFontKind::Small)을 준다(UE DrawDebugString도
    // Small이다).
    void SetFont(const FontStyle& font) noexcept;

    // 보일 글자를 texts와 batch로 바꾼다. 카메라 뒤와 화면 밖의 글자는 빠진다. 보이는 것이 앞과
    // 같으면 다시 그리지 않는다.
    // 오류: 잘못된 view는 InvalidArgument, 글꼴 서비스가 없으면 NotReady, 할당 실패 — 이때는
    // 글자를 모두 지운다. 글자 하나를 셰이핑하지 못하면 그 글자만 빠지고 첫 오류를 돌려준다.
    Result<void> Show(const DebugTextView& view, Span<const DebugTextEntry> texts,
                      const DebugTextBatch& batch) noexcept;
    // 글자를 모두 지운다.
    void Clear() noexcept;

    // 보일 글자 가운데 글꼴 에셋을 아직 읽는 중이라 비어 있는 것이 있는지다.
    bool HasPendingText() const noexcept;

    // 지금 그리는 글자다. 월드 글자가 먼저이고 화면 줄이 뒤다.
    Span<const Item> Items() const noexcept {
        return items_.View();
    }

    // 지금 칠하는 사각형이다. 글자보다 먼저 그린다.
    Span<const Fill> Fills() const noexcept {
        return fills_.View();
    }

    // 들고 있는 레이블 수다(쓰지 않는 것도 센다).
    usize LabelCount() const noexcept {
        return slots_.Size();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    static constexpr usize NoSlot = NumericLimits<usize>::Max();
    static constexpr usize NoLine = NumericLimits<usize>::Max();

    struct Slot {
        SharedPtr<TextLabel> label;
        // 셰이핑한 크기다. 0이면 다시 셰이핑해야 한다.
        float fontSize = 0.0f;
        // 그림자 거리다(픽셀, 0이면 없음).
        float shadowOffset = 0.0f;
        // 이번 Show가 새로 셰이핑했는지다(같은 레이블이어도 다시 그려야 한다).
        bool reshaped = false;
        // 지금 보이는지와 그 자리다(Element 좌표).
        bool used = false;
        Vec2 position{};
        // 해시가 같은 다음 칸이다(없으면 NoSlot).
        usize next = NoSlot;
    };

    // 이번 Show가 보일 글자 하나다. text는 Show 동안만 유효하다.
    struct Request {
        StringView text;
        // 왼쪽 위 자리다(픽셀). above면 글자 아래쪽 가운데다. 줄의 조각이면 셰이핑한 뒤에 정한다.
        Vec2 position{};
        LinearColor color{};
        float fontSize = 0.0f;
        float shadowOffset = 0.0f;
        // 자리 위에 가운데 맞춘다.
        bool above = false;
        // 조각이 든 줄의 번호다(월드 글자면 NoLine).
        usize line = NoLine;
        // 줄 왼쪽에서 잰 조각의 자리다(DebugTextRun::x).
        float runX = DebugTextRunFollows;
        // 이 글자가 쓰는 칸이다(없으면 NoSlot).
        usize slot = NoSlot;
    };

    static uint64 KeyOf(StringView text, float fontSize, float shadowOffset) noexcept;
    // 화면에 보일 수 있는 글자를 requests_에 모은다.
    Result<void> Gather(const DebugTextView& view, Span<const DebugTextEntry> texts,
                        const DebugTextBatch& batch, ErrorCode& failure) noexcept;
    // 화면 안에서 시작하는 줄의 조각을 더한다.
    Result<void> GatherLines(const DebugTextView& view, const DebugTextBatch& batch, float fontSize,
                             ErrorCode& failure) noexcept;
    // location의 자리에 놓을 글자를 더한다. 보일 수 없으면 더하지 않는다.
    Result<void> GatherLabel(const DebugTextView& view, const Vec3d& location,
                             Request&& request) noexcept;
    // 앞에서 쓰던 레이블 가운데 글, 크기, 그림자가 같은 것을 찾아 준다.
    Result<void> MatchLabels() noexcept;
    // 찾지 못한 글자에 남는 레이블이나 새 레이블을 준다. 첫 셰이핑 오류를 failure에 남긴다.
    Result<void> FillLabels(ErrorCode& failure) noexcept;
    Result<void> ShapeSlot(Slot& slot, const Request& request) noexcept;
    // font_를 fontSize로 쓴 지정이다.
    FontStyle FontOf(float fontSize) const noexcept;
    // 보이던 글자와 셰이핑한 레이블을 모두 버린다.
    void DropLabels() noexcept;
    // 위에 가운데 맞출 글자의 왼쪽 위를 정한다. 화면 밖이면 뺀다.
    void PlaceAbove(const DebugTextView& view) noexcept;
    // 화면 줄을 쌓고 바탕과 막대를 nextFills_에 모은다.
    Result<void> StackLines(const DebugTextView& view, const DebugTextBatch& batch) noexcept;
    // first번째부터 line의 조각을 at에서 옆으로 놓고 줄의 높이를 돌려준다. first는 다음 줄의 첫
    // 조각으로 옮긴다. 보이지 않는 줄이면 칸을 놓는다. 화면 오른쪽 밖의 조각은 뺀다.
    float PlaceRuns(const DebugTextView& view, usize line, usize& first, Vec2 at,
                    bool visible) noexcept;
    Result<void> AddFill(const DebugTextView& view, Vec2 position, Vec2 size, Color color) noexcept;
    // fontSize로 쓴 한 줄의 높이다. 재지 못하면 failure에 남기고 글꼴 크기의 픽셀 수를 쓴다.
    float LineHeightOf(float fontSize, ErrorCode& failure) noexcept;
    // requests_와 nextFills_로 다음 items_와 fills_를 만들고 바뀌었으면 다시 배치하고 그린다.
    Result<void> Commit(const DebugTextView& view) noexcept;
    // 쓰지 않는 레이블을 SpareLabels까지만 남긴다.
    void TrimSlots() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    FontStyle font_{};
    Array<Slot> slots_;
    HashMap<uint64, usize> lookup_;
    Array<Request> requests_;
    Array<Item> items_;
    Array<Item> next_;
    Array<Fill> fills_;
    Array<Fill> nextFills_;
    uint64 generation_ = 0;
    // 마지막으로 잰 한 줄 높이와 그 글꼴 크기다(0이면 아직 재지 않았다).
    float lineFontSize_ = 0.0f;
    float lineHeight_ = 0.0f;
    // 화면의 자리와 글자 픽셀 하나의 크기다(Element 좌표).
    Box2<float> clip_{};
    float pixelSize_ = 1.0f;
};

} // namespace rocks::ui
