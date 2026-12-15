#include "PixelClipScenes.h"

#include "PixelCanvas.h"
#include "PixelMask.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/Brush.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/DeferredBox.h>

namespace rocks::ui {

namespace {

// 칸을 채우는 색이다(선형).
constexpr LinearColor PixelClipRed{0.9f, 0.15f, 0.1f, 1};
constexpr LinearColor PixelClipOrange{0.95f, 0.5f, 0.05f, 1};
constexpr LinearColor PixelClipGreen{0.1f, 0.7f, 0.25f, 1};
constexpr LinearColor PixelClipBlue{0.1f, 0.3f, 0.95f, 1};
constexpr LinearColor PixelClipPurple{0.6f, 0.2f, 0.85f, 1};

// clip 다섯 방식 장면의 배치다. 보통 clip 칸(container)은 장면 너비 전체, 세로 30..66이다. 칸
// i는 x = 8 + 50i에서 너비 36, 세로 24..72(container 밖으로 6씩)이고, 자식은 칸에서 사방으로
// (6, 12)씩 넘친다. 칸 사이(14)는 넘침(6)보다 넓어 칸마다 왼쪽 넘침이 옆 칸 허용 영역에 가리지
// 않는다(UO3b 리뷰 L1).
constexpr float PixelClipContainerY = 30;
constexpr float PixelClipContainerHeight = 36;
constexpr float PixelClipCellFirstX = 8;
constexpr float PixelClipCellStride = 50;
constexpr float PixelClipCellTop = -6;
constexpr float PixelClipCellWidth = 36;
constexpr float PixelClipCellHeight = 48;
constexpr float PixelClipOverflowX = 6;
constexpr float PixelClipOverflowY = 12;

// 회전 장벽 장면의 배치다(장면 좌표 32, 16에 64 × 64 장벽, 15도, 가운데 피벗). 장벽 안 보통 clip은
// (16, 16, 32, 32), 그 안 교차 없는 clip은 장벽 기준 (−16, 8, 96, 48)이라 보통 clip을 벗어나고
// 장벽 가로를 넘는다. 보이는 것은 장벽 기준 (0, 8)–(64, 56)을 회전한 사각형이다.
constexpr float PixelBarrierX = 32;
constexpr float PixelBarrierY = 16;
constexpr float PixelBarrierSize = 64;
constexpr float PixelBarrierDegrees = 15.0f;
constexpr Vec2 PixelBarrierPivot{0.5f, 0.5f};
constexpr float PixelBarrierVisibleTop = 8;
constexpr float PixelBarrierVisibleBottom = 56;

// 지연 장면의 배치(장면 좌표)다: 보통 clip 칸, 내용 층 장식, 팝업 층 요소.
constexpr float PixelDeferredContainerX = 16;
constexpr float PixelDeferredContainerY = 16;
constexpr float PixelDeferredContainerWidth = 48;
constexpr float PixelDeferredContainerHeight = 32;
constexpr float PixelDeferredBoxX = 32;
constexpr float PixelDeferredBoxY = 32;
constexpr float PixelDeferredBoxWidth = 56;
constexpr float PixelDeferredBoxHeight = 40;
constexpr float PixelPopupX = 48;
constexpr float PixelPopupY = 40;
constexpr float PixelPopupWidth = 64;
constexpr float PixelPopupHeight = 40;
// 칸 안 보통 자식이 칸에서 넘치는 양이다.
constexpr float PixelDeferredOverflow = 8;

// OffscreenLayer 장면의 배치다(장면 좌표 32, 16에 64 × 64 레이어). 교차 없는 clip은 레이어 안
// (−16, −8)에서 96 × 80이라 레이어를 넘는다.
constexpr float PixelLayerX = 32;
constexpr float PixelLayerY = 16;
constexpr float PixelLayerSize = 64;
constexpr float PixelLayerInnerX = -16;
constexpr float PixelLayerInnerY = -8;
constexpr float PixelLayerInnerWidth = 96;
constexpr float PixelLayerInnerHeight = 80;

// 받은 영역 전체를 한 색으로 칠한다.
Result<void> PixelClipFill(const Geometry& geometry, PaintList& list, int32 layer,
                           LinearColor color) noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return list.TryAddBrush(geometry, brush, color, layer);
}

Result<void> PaintPixelClipRed(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    return PixelClipFill(geometry, list, layer, PixelClipRed);
}

Result<void> PaintPixelClipOrange(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    return PixelClipFill(geometry, list, layer, PixelClipOrange);
}

Result<void> PaintPixelClipGreen(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    return PixelClipFill(geometry, list, layer, PixelClipGreen);
}

Result<void> PaintPixelClipBlue(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    return PixelClipFill(geometry, list, layer, PixelClipBlue);
}

Result<void> PaintPixelClipPurple(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    return PixelClipFill(geometry, list, layer, PixelClipPurple);
}

// 부모 왼쪽 위 기준 (x, y)에 width × height로 두는 칸이다.
CanvasSlot PixelClipSlot(float x, float y, float width, float height) noexcept {
    CanvasSlot slot;
    slot.anchorMin = {0, 0};
    slot.anchorMax = {0, 0};
    slot.offset = {x, y, width, height};
    slot.alignment = {0, 0};
    return slot;
}

Result<SharedPtr<AnchorCanvas>> MakePixelClipPanel(Allocator& allocator,
                                                   ElementClipping clipping) noexcept {
    auto panel = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    if (panel) {
        panel.Value()->SetClipping(clipping);
    }

    return panel;
}

// parent 칸에 paint로 칠하는 캔버스를 둔다.
Result<void> AddPixelClipFill(Allocator& allocator, AnchorCanvas& parent, PixelPaint paint,
                              const CanvasSlot& slot) noexcept {
    auto canvas = SharedPtr<PixelCanvas>::TryMake(allocator, allocator, paint);
    if (!canvas) {
        return Result<void>::Failure(canvas.Error());
    }

    return parent.TryAddSlot(canvas.Value(), slot);
}

// 회전 장벽의 render 변환이다.
AffineTransform2D PixelBarrierRotation() noexcept {
    const float angle = math::DegreesToRadians(PixelBarrierDegrees);
    const float c = math::Cos(angle);
    const float s = math::Sin(angle);
    return {c, -s, s, c, 0, 0};
}

using PixelBuilt = Result<SharedPtr<Element>>;

} // namespace

Result<SharedPtr<Element>> BuildPixelClipModes(Allocator& allocator, FontText&) noexcept {
    constexpr ElementClipping Modes[] = {ElementClipping::Inherit, ElementClipping::ClipToBounds,
                                         ElementClipping::ClipToBoundsWithoutIntersecting,
                                         ElementClipping::ClipToBoundsAlways,
                                         ElementClipping::OnDemand};
    constexpr PixelPaint Fills[] = {&PaintPixelClipRed, &PaintPixelClipOrange, &PaintPixelClipGreen,
                                    &PaintPixelClipBlue, &PaintPixelClipPurple};
    static_assert(sizeof(Modes) / sizeof(Modes[0]) == sizeof(Fills) / sizeof(Fills[0]),
                  "Every clip mode needs a fill");

    auto root = MakePixelClipPanel(allocator, ElementClipping::Inherit);
    auto container = MakePixelClipPanel(allocator, ElementClipping::ClipToBounds);
    if (!root || !container) {
        return PixelBuilt::Failure(!root ? root.Error() : container.Error());
    }

    if (auto added = root.Value()->TryAddSlot(container.Value(),
                                              PixelClipSlot(0, PixelClipContainerY,
                                                            static_cast<float>(PixelClipModesWidth),
                                                            PixelClipContainerHeight));
        !added) {
        return PixelBuilt::Failure(added.Error());
    }

    // 항상 clip 칸은 넘치는 자식을 교차 없는 clip으로 둔다. 항상 clip이 장벽이라 자식이 제 경계로
    // 벗어나지 못한다(UE Clipping.cpp AlwaysClip 탐색 — ClipToBounds 칸이었다면 벗어난다).
    constexpr usize AlwaysCell = 3;
    static_assert(Modes[AlwaysCell] == ElementClipping::ClipToBoundsAlways,
                  "The always cell index must name ClipToBoundsAlways");
    const CanvasSlot overflowing = PixelClipSlot(-PixelClipOverflowX, -PixelClipOverflowY,
                                                 PixelClipCellWidth + 2 * PixelClipOverflowX,
                                                 PixelClipCellHeight + 2 * PixelClipOverflowY);
    for (usize index = 0; index < sizeof(Modes) / sizeof(Modes[0]); ++index) {
        auto cell = MakePixelClipPanel(allocator, Modes[index]);
        if (!cell) {
            return PixelBuilt::Failure(cell.Error());
        }

        const float x = PixelClipCellFirstX + PixelClipCellStride * static_cast<float>(index);
        if (auto added = container.Value()->TryAddSlot(
                cell.Value(),
                PixelClipSlot(x, PixelClipCellTop, PixelClipCellWidth, PixelClipCellHeight));
            !added) {
            return PixelBuilt::Failure(added.Error());
        }

        if (index != AlwaysCell) {
            if (auto added = AddPixelClipFill(allocator, *cell.Value(), Fills[index], overflowing);
                !added) {
                return PixelBuilt::Failure(added.Error());
            }

            continue;
        }

        auto escaping =
            MakePixelClipPanel(allocator, ElementClipping::ClipToBoundsWithoutIntersecting);
        if (!escaping) {
            return PixelBuilt::Failure(escaping.Error());
        }

        Result<void> added = cell.Value()->TryAddSlot(escaping.Value(), overflowing);
        if (added) {
            added =
                AddPixelClipFill(allocator, *escaping.Value(), Fills[index],
                                 PixelClipSlot(0, 0, overflowing.offset.z, overflowing.offset.w));
        }

        if (!added) {
            return PixelBuilt::Failure(added.Error());
        }
    }

    return PixelBuilt::Success(SharedPtr<Element>(Move(root.Value())));
}

Result<void> MaskPixelClipModes(PixelMask& mask) noexcept {
    constexpr usize InheritCell = 0;
    constexpr usize WithoutIntersectingCell = 2;
    constexpr usize CellCount = 5;
    const float cellTop = PixelClipContainerY + PixelClipCellTop;
    for (usize index = 0; index < CellCount; ++index) {
        const float x = PixelClipCellFirstX + PixelClipCellStride * static_cast<float>(index);
        if (index == InheritCell) {
            // 자르지 않으므로 container clip만 받는다.
            mask.AddRect(x - PixelClipOverflowX, PixelClipContainerY,
                         PixelClipCellWidth + 2 * PixelClipOverflowX, PixelClipContainerHeight);
        } else if (index == WithoutIntersectingCell) {
            // container clip 대신 자기 경계만(장벽이 없다).
            mask.AddRect(x, cellTop, PixelClipCellWidth, PixelClipCellHeight);
        } else {
            // 자기 경계 ∩ container(OnDemand는 원하는 크기가 넘쳐 ClipToBounds, 항상 clip 칸의
            // 교차 없는 자식은 장벽인 칸 clip ∩ container에 머문다).
            mask.AddRect(x, PixelClipContainerY, PixelClipCellWidth, PixelClipContainerHeight);
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<Element>> BuildPixelRotatedBarrier(Allocator& allocator, FontText&) noexcept {
    constexpr float ClipPanelOffset = 16;
    constexpr float ClipPanelSize = 32;
    // 교차 없는 clip의 장벽 기준 자리(−16, 8, 96, 48)를 보통 clip 칸 기준으로 옮긴 값이다.
    constexpr float InnerX = -16 - ClipPanelOffset;
    constexpr float InnerY = PixelBarrierVisibleTop - ClipPanelOffset;
    constexpr float InnerWidth = 96;
    constexpr float InnerHeight = PixelBarrierVisibleBottom - PixelBarrierVisibleTop;
    constexpr float FillOverflow = 16;

    auto root = MakePixelClipPanel(allocator, ElementClipping::Inherit);
    auto barrier = MakePixelClipPanel(allocator, ElementClipping::ClipToBoundsAlways);
    auto clipPanel = MakePixelClipPanel(allocator, ElementClipping::ClipToBounds);
    auto inner = MakePixelClipPanel(allocator, ElementClipping::ClipToBoundsWithoutIntersecting);
    if (!root || !barrier || !clipPanel || !inner) {
        return PixelBuilt::Failure(ErrorCode::OutOfMemory);
    }

    if (auto rotated =
            barrier.Value()->SetRenderTransform(PixelBarrierRotation(), PixelBarrierPivot);
        !rotated) {
        return PixelBuilt::Failure(rotated.Error());
    }

    auto added = root.Value()->TryAddSlot(
        barrier.Value(),
        PixelClipSlot(PixelBarrierX, PixelBarrierY, PixelBarrierSize, PixelBarrierSize));
    if (added) {
        added = barrier.Value()->TryAddSlot(
            clipPanel.Value(),
            PixelClipSlot(ClipPanelOffset, ClipPanelOffset, ClipPanelSize, ClipPanelSize));
    }

    if (added) {
        added = clipPanel.Value()->TryAddSlot(
            inner.Value(), PixelClipSlot(InnerX, InnerY, InnerWidth, InnerHeight));
    }

    if (added) {
        added = AddPixelClipFill(allocator, *inner.Value(), &PaintPixelClipOrange,
                                 PixelClipSlot(-FillOverflow, -FillOverflow,
                                               InnerWidth + 2 * FillOverflow,
                                               InnerHeight + 2 * FillOverflow));
    }

    if (!added) {
        return PixelBuilt::Failure(added.Error());
    }

    return PixelBuilt::Success(SharedPtr<Element>(Move(root.Value())));
}

Result<void> MaskPixelRotatedBarrier(PixelMask& mask) noexcept {
    // 장벽 기준 보이는 사각형을 가운데 피벗으로 회전해 장면 좌표로 옮긴다.
    const AffineTransform2D rotation = PixelBarrierRotation();
    const Vec2 pivot(PixelBarrierSize * PixelBarrierPivot.x,
                     PixelBarrierSize * PixelBarrierPivot.y);
    const Vec2 origin(PixelBarrierX, PixelBarrierY);
    const Vec2 local[] = {{0, PixelBarrierVisibleTop},
                          {PixelBarrierSize, PixelBarrierVisibleTop},
                          {PixelBarrierSize, PixelBarrierVisibleBottom},
                          {0, PixelBarrierVisibleBottom}};
    constexpr usize QuadCorners = 4;
    Vec2 corners[QuadCorners];
    for (usize index = 0; index < QuadCorners; ++index) {
        const Vec2 turned = rotation.Apply(local[index] - pivot);
        corners[index] = origin + pivot + turned;
    }

    mask.AddConvexQuad(corners);
    return Result<void>::Success();
}

Result<SharedPtr<Element>> BuildPixelDeferredLayers(Allocator& allocator, FontText&) noexcept {
    auto root = MakePixelClipPanel(allocator, ElementClipping::Inherit);
    auto container = MakePixelClipPanel(allocator, ElementClipping::ClipToBounds);
    // 지연 두 요소는 제 경계로 자르고 자식이 넘친다(지연 그리기 안에서도 제 clip이 걸리는지 — UE
    // ExecutePaint가 위젯 Paint를 다시 불러 제 clip을 건다, UO3b 리뷰 nit3).
    auto popup = MakePixelClipPanel(allocator, ElementClipping::ClipToBounds);
    auto decoration = MakePixelClipPanel(allocator, ElementClipping::ClipToBounds);
    auto deferred = SharedPtr<DeferredBox>::TryMake(allocator, allocator);
    if (!root || !container || !popup || !decoration || !deferred) {
        return PixelBuilt::Failure(ErrorCode::OutOfMemory);
    }

    // 팝업 층 요소를 트리에서 먼저 두어도 팝업 층이 내용 층 장식 위다(48.3절 두 단계).
    popup.Value()->SetPaintDeferral(PaintDeferral::Popup);
    auto added = root.Value()->TryAddSlot(
        container.Value(),
        PixelClipSlot(PixelDeferredContainerX, PixelDeferredContainerY, PixelDeferredContainerWidth,
                      PixelDeferredContainerHeight));
    if (added) {
        added = AddPixelClipFill(
            allocator, *container.Value(), &PaintPixelClipGreen,
            PixelClipSlot(-PixelDeferredOverflow, -PixelDeferredOverflow,
                          PixelDeferredContainerWidth + 2 * PixelDeferredOverflow,
                          PixelDeferredContainerHeight + 2 * PixelDeferredOverflow));
    }

    if (added) {
        added = container.Value()->TryAddSlot(popup.Value(),
                                              PixelClipSlot(PixelPopupX - PixelDeferredContainerX,
                                                            PixelPopupY - PixelDeferredContainerY,
                                                            PixelPopupWidth, PixelPopupHeight));
    }

    if (added) {
        added = AddPixelClipFill(allocator, *popup.Value(), &PaintPixelClipBlue,
                                 PixelClipSlot(-PixelDeferredOverflow, -PixelDeferredOverflow,
                                               PixelPopupWidth + 2 * PixelDeferredOverflow,
                                               PixelPopupHeight + 2 * PixelDeferredOverflow));
    }

    if (added) {
        added = AddPixelClipFill(allocator, *decoration.Value(), &PaintPixelClipOrange,
                                 PixelClipSlot(-PixelDeferredOverflow, -PixelDeferredOverflow,
                                               PixelDeferredBoxWidth + 2 * PixelDeferredOverflow,
                                               PixelDeferredBoxHeight + 2 * PixelDeferredOverflow));
    }

    if (added) {
        added = deferred.Value()->TryAddChild(decoration.Value());
    }

    if (added) {
        added = container.Value()->TryAddSlot(
            deferred.Value(), PixelClipSlot(PixelDeferredBoxX - PixelDeferredContainerX,
                                            PixelDeferredBoxY - PixelDeferredContainerY,
                                            PixelDeferredBoxWidth, PixelDeferredBoxHeight));
    }

    if (!added) {
        return PixelBuilt::Failure(added.Error());
    }

    return PixelBuilt::Success(SharedPtr<Element>(Move(root.Value())));
}

Result<void> MaskPixelDeferredLayers(PixelMask& mask) noexcept {
    mask.AddRect(PixelDeferredContainerX, PixelDeferredContainerY, PixelDeferredContainerWidth,
                 PixelDeferredContainerHeight);
    mask.AddRect(PixelDeferredBoxX, PixelDeferredBoxY, PixelDeferredBoxWidth,
                 PixelDeferredBoxHeight);
    mask.AddRect(PixelPopupX, PixelPopupY, PixelPopupWidth, PixelPopupHeight);
    return Result<void>::Success();
}

Result<SharedPtr<Element>> BuildPixelOffscreenLayer(Allocator& allocator, FontText&) noexcept {
    auto root = MakePixelClipPanel(allocator, ElementClipping::Inherit);
    auto layer = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
    auto content = MakePixelClipPanel(allocator, ElementClipping::Inherit);
    auto inner = MakePixelClipPanel(allocator, ElementClipping::ClipToBoundsWithoutIntersecting);
    if (!root || !layer || !content || !inner) {
        return PixelBuilt::Failure(ErrorCode::OutOfMemory);
    }

    auto added = root.Value()->TryAddSlot(
        layer.Value(), PixelClipSlot(PixelLayerX, PixelLayerY, PixelLayerSize, PixelLayerSize));
    if (added) {
        added = layer.Value()->TryAddChild(content.Value());
    }

    if (added) {
        added = content.Value()->TryAddSlot(
            inner.Value(), PixelClipSlot(PixelLayerInnerX, PixelLayerInnerY, PixelLayerInnerWidth,
                                         PixelLayerInnerHeight));
    }

    if (added) {
        added = AddPixelClipFill(allocator, *inner.Value(), &PaintPixelClipPurple,
                                 PixelClipSlot(0, 0, PixelLayerInnerWidth, PixelLayerInnerHeight));
    }

    if (!added) {
        return PixelBuilt::Failure(added.Error());
    }

    return PixelBuilt::Success(SharedPtr<Element>(Move(root.Value())));
}

Result<void> MaskPixelOffscreenLayer(PixelMask& mask) noexcept {
    mask.AddRect(PixelLayerX, PixelLayerY, PixelLayerSize, PixelLayerSize);
    return Result<void>::Success();
}

} // namespace rocks::ui
