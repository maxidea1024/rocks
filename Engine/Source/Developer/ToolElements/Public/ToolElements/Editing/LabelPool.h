#pragma once

#include <Core/Containers/Array.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// 화면이 직접 놓고 그리는 글자들이다(축 눈금·막대 이름). 요소 트리에 넣지 않으므로 이동·확대로
// 글자가 바뀌어도 배치가 번지지 않는다. 레이블은 다시 쓴다.
//
// 사용 예(다시 만들 때 → 배치 → 그리기):
//   labels.Begin();
//   (void)labels.Add(shaper, "1s", fontSize, color, {x, y}, {0, 1});
//   labels.End();
//   (void)labels.Arrange(geometry);
//   (void)labels.Paint(list, layer);
class ROCKS_TOOLELEMENTS_API LabelPool final {
public:
    explicit LabelPool(Allocator& allocator) noexcept;
    ~LabelPool() noexcept;

    void Begin() noexcept;
    // text를 at에 놓는다. pivot은 글자 상자에서 at에 닿는 자리다(0–1). 오류: 셰이핑·할당 실패(그
    // 글자는 그리지 않는다).
    Result<void> Add(TextShaper& shaper, StringView text, float fontSize, ColorRef color, Vec2 at,
                     Vec2 pivot) noexcept;
    // Add와 같지만 앞의 count개 가운데 하나와 겹치거나 상자의 오른쪽이 right를 넘으면 놓지 않는다.
    // 구석에서 만나는 두 축의 글자처럼 먼저 놓은 쪽이 남고, 화면 끝에서 잘릴 글자는 나오지 않는다.
    Result<void> AddIfClear(usize count, float right, TextShaper& shaper, StringView text,
                            float fontSize, ColorRef color, Vec2 at, Vec2 pivot) noexcept;
    // 쓰지 않은 레이블을 버린다.
    void End() noexcept;

    usize Count() const noexcept;
    StringView TextAt(usize index) const noexcept;
    // 글자 상자의 크기다. 크기를 보고 자리를 정하려면 아무 자리에나 넣고 MoveTo로 옮긴다.
    Vec2 SizeAt(usize index) const noexcept;
    void MoveTo(usize index, Vec2 at, Vec2 pivot) noexcept;
    // at은 geometry의 로컬 픽셀이다.
    Result<void> Arrange(const Geometry& geometry) noexcept;
    Result<void> Paint(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintOne(PaintList& list, usize index, int32 layer) const noexcept;

private:
    struct Placed {
        SharedPtr<TextLabel> label;
        Vec2 at{};
        Vec2 pivot{};
    };

    Box2<float> BoxAt(usize index) const noexcept;

    Allocator& allocator_;
    Array<Placed> labels_;
    usize used_ = 0;
};

} // namespace rocks::ui
