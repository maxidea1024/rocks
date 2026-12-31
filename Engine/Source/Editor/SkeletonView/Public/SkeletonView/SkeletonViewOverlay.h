#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <SkeletonView/SkeletonViewLayer.h>
#include <SkeletonView/ViewportNameLabels.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Element.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 뼈대를 그리는 viewport 위의 글이다(Docs/Design/MeshEditor 17.5절 11): 본과 소켓의 이름, 너무 많아
// 그리지 않은 것, 맨 윗줄에 창이 쓰는 글 하나. viewport 그림과 같은 자리에 놓고, 마우스는 지나간다.
// UI 스레드 전용이다.
//
// 사용 예:
//   auto overlay = SharedPtr<SkeletonViewOverlay>::TryMake(allocator, allocator, shaper);
//   (void)overlay.Value()->Initialize();
//   (void)viewport->SetOverlay(SharedPtr<ui::Element>(overlay.Value()));
//   overlay.Value()->SetSkipped(SkeletonViewLayerBit(SkeletonViewLayer::Bones));
class ROCKS_SKELETONVIEW_API SkeletonViewOverlay final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonViewOverlay, Element)

public:
    SkeletonViewOverlay(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 안의 요소를 짓는다(한 번). 오류: 두 번 AlreadyExists, 글·할당의 오류.
    Result<void> Initialize() noexcept;

    // ViewportNameLabels::SetLabels와 같다.
    void SetNames(Span<const ViewportNameLabel> names, NamePool& pool, float dpiScale) noexcept;
    // 그리지 않은 것들이다(SkeletonViewLayerBit).
    void SetSkipped(uint32 layers) noexcept;
    // 이름과 그리지 않은 것을 지운다. 윗줄의 글은 남는다.
    void ClearAll() noexcept;

    // 맨 윗줄의 글을 바꾸고 보인다(빈 글이면 감춘다). 오류: 글을 짓는 오류. 그때는 감춘다.
    Result<void> SetCaption(const Text& caption) noexcept;

    // 보이는 이름이다(시험·self-test).
    Span<const ViewportNameLabel> Names() const noexcept;

    uint32 Skipped() const noexcept {
        return skipped_;
    }

    // 윗줄에 보이는 글이다. 감췄으면 비어 있다(시험·self-test).
    StringView Caption() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 그림자가 있는 숨은 글을 자식으로 더한다.
    Result<SharedPtr<ui::TextLabel>> AddLine(const Text& text, const ui::ColorRef& color) noexcept;
    void ShowCaption(bool shown) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ViewportNameLabels> names_;
    SharedPtr<ui::TextLabel> caption_;
    bool isCaptionShown_ = false;
    SharedPtr<ui::TextLabel> warnings_[SkeletonViewLayerCount];
    uint32 skipped_ = 0;
};

} // namespace rocks::editor
