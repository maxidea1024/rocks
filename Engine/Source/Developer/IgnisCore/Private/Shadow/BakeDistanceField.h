#pragma once

#include <Core/Containers/Array.h>
#include <IgnisCore/Estimate/BakeLightEmitter.h>

#include "BakeCellBits.h"
#include "BakeShadowCells.h"
#include "BakeShadowDistance.h"
#include "BakeShadowTexels.h"

namespace rocks::ignis {

// 할당 하나에서 광원 하나의 그림자 거리장이다(Docs/Design/Ignis 14.11.7절 2–8단계). 가시성이 바뀌는
// 경계를 배율²로 나눈 칸에서 찾고, 경계까지의 장면 거리를 texel에 퍼뜨린다.
//
// 예:
//   BakeDistanceField field(context, texels, emitter, upsample);
//   field.FindVisibility();
//   if (field.IsRelevant()) { field.WriteTo(channel, 1.0f); }
class BakeDistanceField {
public:
    // 인자는 모두 이 객체보다 오래 살아야 한다.
    BakeDistanceField(const BakeShadowContext& context, const BakeShadowTexels& texels,
                      const BakeLightEmitter& emitter, uint32 upsample) noexcept
        : context_(&context), texels_(&texels), emitter_(&emitter), upsample_(upsample),
          states_(context.Memory()), borders_(context.Memory()), rowBorders_(context.Memory()),
          edges_(context.Memory()), rowEdges_(context.Memory()) {
    }

    // texel마다 광선 하나로 보이는지 정한다.
    ErrorCode FindVisibility() noexcept;

    // 보이는 texel이 표본점 있는 texel의 0.0005배보다 많은지다. 아니면 그림자 맵을 만들지 않는다.
    bool IsRelevant() const noexcept {
        return visibleCount_ * BakeShadowUnoccludedDivisor > texels_->PointCount();
    }

    // 비추는 texel 가운데 아직 값이 없는 칸(BakeShadowNotCovered)에 값을 쓴다.
    // gain은 채널의 폭에 맞춘 기울기다(SteepenBakeShadow).
    ErrorCode WriteTo(Array<float>& channel, float gain) noexcept;

private:
    static constexpr uint8 ReachedState = 1;
    static constexpr uint8 VisibleState = 2;

    // 이웃과 가시성이 다른 texel이다.
    struct Border {
        uint32 texel = 0;
        // 덮인 칸이 없어 저해상도 점을 가운데 칸에 쓴다.
        bool usesLowPoint = false;
        // 거리를 받는 자리의 가시성이다.
        bool isReceiverVisible = false;
        BakeCellBits covered;
        BakeCellBits visible;
        Vec3 receiver;
    };

    // 보이는 칸과 맞닿은 가려진 칸이다. 여기서 주변 texel로 거리를 퍼뜨린다.
    struct Edge {
        Vec3 position;
        uint32 x = 0;
        uint32 y = 0;
        uint32 rangeX = 0;
        uint32 rangeY = 0;
    };

    struct CellPoint {
        BakeShadowPoint point;
        bool isTwoSided = false;
    };

    bool IsReached(usize texel) const noexcept {
        return (states_[texel] & ReachedState) != 0;
    }

    bool IsVisible(usize texel) const noexcept {
        return (states_[texel] & VisibleState) != 0;
    }

    uint32 CellCount() const noexcept {
        return upsample_ * upsample_;
    }

    ErrorCode TraceTile(const BakeTexelRect& tile, uint32& visibleCount) noexcept;
    bool IsBorder(uint32 x, uint32 y) const noexcept;
    ErrorCode CollectBorders() noexcept;
    // 할당 texel의 경계 번호이거나 BakeNoIndex다.
    uint32 FindBorder(uint32 x, uint32 y) const noexcept;
    ErrorCode CollectTileBorders(const BakeTexelRect& tile, Array<uint32>& borders) const noexcept;
    ErrorCode TraceCells(const BakeTexelRect& tile) noexcept;
    uint32 ReceiverCellOf(const Border& border) const noexcept;
    CellPoint PointOf(const Border& border, const BakeShadowCells& cells, usize slot,
                      uint32 cell) const noexcept;
    bool IsLightBehind(const BakeShadowPoint& point) const noexcept;

    // (x, y)는 할당 전체의 칸 좌표다.
    bool IsVisibleCell(int64 x, int64 y) const noexcept;
    bool IsEdgeCell(const Border& border, uint32 cell) const noexcept;
    // 경계 점을 세고 쓰는 자리의 번호다((줄, tile 칸)마다 하나). tile마다 다른 번호를 쓴다.
    usize EdgeSlotOf(const Border& border) const noexcept;
    ErrorCode CountTileEdges(const BakeTexelRect& tile, Array<usize>& starts) const noexcept;
    // starts가 가리키는 자리부터 edges_에 쓰고 그만큼 옮긴다.
    ErrorCode FillTileEdges(const BakeTexelRect& tile, Array<usize>& starts) noexcept;
    Edge EdgeOf(const Border& border, const BakeShadowCells& cells, usize slot,
                uint32 cell) const noexcept;
    ErrorCode CollectEdges() noexcept;
    ErrorCode SpreadRow(uint32 y, Array<float>& channel, float gain) const noexcept;

    const BakeShadowContext* context_;
    const BakeShadowTexels* texels_;
    const BakeLightEmitter* emitter_;
    uint32 upsample_;
    usize visibleCount_ = 0;
    // texel마다의 상태다.
    Array<uint8> states_;
    // texel 번호 순서다.
    Array<Border> borders_;
    // 줄마다의 시작이다(줄 수 + 1).
    Array<uint32> rowBorders_;
    // 줄 순서로 모은 경계 점이다.
    Array<Edge> edges_;
    Array<usize> rowEdges_;
};

} // namespace rocks::ignis
