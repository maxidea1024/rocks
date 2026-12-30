#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <SkeletonView/SkeletonViewOverlay.h>
#include <SkeletonView/ViewportNameLabels.h>
#include <UiCore/Element.h>

namespace rocks::ui {} // namespace rocks::ui

namespace rocks::editor {

// 스킨 메시 viewport 위의 글이다(Docs/Design/MeshEditor 17.5절 11, 14.8절 8): 뼈대 보기의 글과, 그
// 맨 윗줄에 쓰는 포인터 아래의 천 값. viewport 그림과 같은 자리에 놓고, 마우스는 지나간다. UI
// 스레드 전용이다.
//
// 사용 예:
//   auto overlay = SharedPtr<SkeletalMeshOverlay>::TryMake(allocator, allocator, shaper);
//   (void)overlay.Value()->Initialize();
//   (void)viewport->SetOverlay(SharedPtr<ui::Element>(overlay.Value()));
//   overlay.Value()->SetSkipped(SkeletonViewLayerBit(SkeletonViewLayer::Bones));
class SkeletalMeshOverlay final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletalMeshOverlay, Element)

public:
    SkeletalMeshOverlay(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 안의 요소를 짓는다(한 번). 오류: 두 번 AlreadyExists, 글·할당의 오류.
    Result<void> Initialize() noexcept;

    // 아래 셋은 SkeletonViewOverlay의 것과 같다.
    void SetNames(Span<const ViewportNameLabel> names, NamePool& pool, float dpiScale) noexcept {
        skeleton_->SetNames(names, pool, dpiScale);
    }
    void SetSkipped(uint32 layers) noexcept {
        skeleton_->SetSkipped(layers);
    }
    void ClearAll() noexcept {
        skeleton_->ClearAll();
    }

    // 왼쪽 위 첫 줄에 천 값을 쓴다(비었으면 "N/A" — UE ClothPaintViewportValueText). 칠하기가 켜진
    // 동안 그릴 때마다 불러도 된다: 값이 같으면 아무 일도 없다.
    void ShowClothValue(Optional<float> value) noexcept;
    void HideClothValue() noexcept;

    // 보이는 이름이다(시험·self-test).
    Span<const ViewportNameLabel> Names() const noexcept {
        return skeleton_->Names();
    }

    uint32 Skipped() const noexcept {
        return skeleton_->Skipped();
    }

    // 천 값의 줄이다. 숨겼으면 비어 있다(시험·self-test).
    StringView ClothValueLine() const noexcept {
        return skeleton_->Caption();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<SkeletonViewOverlay> skeleton_;
    // 천 값을 보이는 중이면 그 값이다. 값이 없는 자리면 안의 값이 비어 있다.
    Optional<Optional<float>> clothValue_{};
};

} // namespace rocks::editor
