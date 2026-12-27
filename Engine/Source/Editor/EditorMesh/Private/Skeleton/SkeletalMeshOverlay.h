#pragma once

#include "../Viewport/ViewportNameLabels.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

// 너무 많아 그리지 않을 수 있는 것들이다. 경고 줄의 차례다.
enum class SkeletalMeshLayer : uint8 {
    Sockets,
    Bones,
    BoneNames
};
inline constexpr uint32 SkeletalMeshLayerCount = 3;

// 스킨 메시 viewport 위의 글이다(Docs/Design/MeshEditor 17.5절 11, 14.8절 8): 본과 소켓의 이름,
// 너무 많아 그리지 않은 것, 칠하는 동안 포인터 아래의 천 값. viewport 그림과 같은 자리에 놓고,
// 마우스는 지나간다. UI 스레드 전용이다.
//
// 사용 예:
//   auto overlay = SharedPtr<SkeletalMeshOverlay>::TryMake(allocator, allocator, shaper);
//   (void)overlay.Value()->Initialize();
//   (void)viewport->SetOverlay(SharedPtr<ui::Element>(overlay.Value()));
//   overlay.Value()->SetSkipped(1u << static_cast<uint32>(SkeletalMeshLayer::Bones));
class SkeletalMeshOverlay final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletalMeshOverlay, Element)

public:
    SkeletalMeshOverlay(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 안의 요소를 짓는다(한 번). 오류: 두 번 AlreadyExists, 글·할당의 오류.
    Result<void> Initialize() noexcept;

    // ViewportNameLabels::SetLabels와 같다.
    void SetNames(Span<const ViewportNameLabel> names, NamePool& pool, float dpiScale) noexcept;
    // 그리지 않은 것들이다(1 << SkeletalMeshLayer).
    void SetSkipped(uint32 layers) noexcept;
    // 이름과 그리지 않은 것을 지운다. 천 값은 남는다.
    void ClearAll() noexcept;

    // 왼쪽 위 첫 줄에 천 값을 쓴다(비었으면 "N/A" — UE ClothPaintViewportValueText). 칠하기가 켜진
    // 동안 그릴 때마다 불러도 된다: 값이 같으면 아무 일도 없다.
    void ShowClothValue(Optional<float> value) noexcept;
    void HideClothValue() noexcept;

    // 보이는 이름이다(시험·self-test).
    Span<const ViewportNameLabel> Names() const noexcept;

    uint32 Skipped() const noexcept {
        return skipped_;
    }

    // 천 값의 줄이다. 숨겼으면 비어 있다(시험·self-test).
    StringView ClothValueLine() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 그림자가 있는 숨은 글을 자식으로 더한다.
    Result<SharedPtr<ui::TextLabel>> AddLine(const Text& text, const ui::ColorRef& color) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ViewportNameLabels> names_;
    SharedPtr<ui::TextLabel> clothLabel_;
    // clothLabel_이 보이는 값이다.
    Optional<float> clothValue_{};
    // clothLabel_이 clothValue_의 글이다.
    bool clothBound_ = true;
    bool showsCloth_ = false;
    SharedPtr<ui::TextLabel> warnings_[SkeletalMeshLayerCount];
    uint32 skipped_ = 0;
};

} // namespace rocks::editor
