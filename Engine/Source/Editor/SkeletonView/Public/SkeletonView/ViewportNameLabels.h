#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 화면에 쓸 이름 하나다. pixel은 viewport 물리 픽셀이고 글의 왼쪽 위가 놓인다.
struct ViewportNameLabel {
    Name name{};
    // 있으면 이름 앞에 "번호: "로 쓴다.
    Optional<uint32> number{};
    Vec2d pixel{};

    friend bool operator==(const ViewportNameLabel&, const ViewportNameLabel&) noexcept = default;
};

// viewport 그림 위에 이름들을 쓰는 요소다(Docs/Design/MeshEditor 16.6절 7, 17.5절 11). 그림과 같은
// 자리에 놓고, 마우스는 지나간다. 값은 도구가 그릴 때마다 준다. 글을 만들지 못하면 Warning을 남기고
// 모두 감춘다. UI 스레드 전용이다.
//
// 사용 예:
//   auto labels = SharedPtr<ViewportNameLabels>::TryMake(allocator, allocator, shaper, color);
//   labels.Value()->SetLabels(names, pool, view.DpiScale());
class ROCKS_SKELETONVIEW_API ViewportNameLabels final : public ui::Element {
    ROCKS_UI_ELEMENT(ViewportNameLabels, Element)

public:
    ViewportNameLabels(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                       const LinearColor& color) noexcept;

    // 이름들을 바꾼다. dpiScale은 논리 픽셀당 물리 픽셀이다.
    void SetLabels(Span<const ViewportNameLabel> labels, NamePool& names, float dpiScale) noexcept;
    void ClearLabels() noexcept;

    Span<const ViewportNameLabel> Labels() const noexcept {
        return labels_.View();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 레이블에 묶인 글이다. 같으면 글을 다시 짓지 않는다.
    struct Bound {
        Name name{};
        Optional<uint32> number{};
    };

    Result<void> BindAll(NamePool& names) noexcept;
    Result<void> BindText(usize index, const Text& text) noexcept;
    void ShowBound() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    LinearColor color_;
    Array<ViewportNameLabel> labels_;
    // 레이블은 줄어도 남겨 감춘다. bound_와 같은 차례다.
    Array<SharedPtr<ui::TextLabel>> elements_;
    Array<Bound> bound_;
    float dpiScale_ = 1.0f;
};

} // namespace rocks::editor
