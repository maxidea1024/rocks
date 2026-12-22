#pragma once

#include <Core/CancelToken.h>
#include <IgnisCore/Backend/BakeBackend.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Estimate/BakeLightTarget.h>
#include <IgnisCore/Estimate/BakeSequence.h>
#include <IgnisCore/Estimate/BakeTileTriangles.h>

#include "../Estimate/BakeTexelPointMaker.h"
#include "BakeShadowPoint.h"

namespace rocks::ignis {

// 할당 하나의 정적 그림자를 굽는 동안 함께 쓰는 값이다(Docs/Design/Ignis 14.11.7절).
class BakeShadowContext {
public:
    // tiles는 allocation에서 만든 목록이고 backend는 Prepare를 마쳤다. 인자는 모두 이 객체보다 오래
    // 살아야 한다.
    BakeShadowContext(const BakeScene& scene, const BakeTileTriangles& tiles, BakeBackend& backend,
                      BakeWorkSplitter& splitter, const CancelToken& cancel,
                      Allocator& allocator) noexcept;

    const BakeScene& Scene() const noexcept {
        return *scene_;
    }

    const BakeInstance& Instance() const noexcept {
        return *instance_;
    }

    const BakeTexelPointMaker& Maker() const noexcept {
        return maker_;
    }

    BakeBackend& Backend() const noexcept {
        return *backend_;
    }

    BakeWorkSplitter& Splitter() const noexcept {
        return *splitter_;
    }

    const CancelToken& Cancel() const noexcept {
        return *cancel_;
    }

    Allocator& Memory() const noexcept {
        return *allocator_;
    }

    uint32 AllocationIndex() const noexcept {
        return tiles_->Allocation();
    }

    uint32 Resolution() const noexcept {
        return resolution_;
    }

    usize TexelCount() const noexcept {
        return static_cast<usize>(resolution_) * resolution_;
    }

    usize TexelAt(uint32 x, uint32 y) const noexcept {
        return static_cast<usize>(y) * resolution_ + x;
    }

    uint32 TilesPerSide() const noexcept {
        return tilesPerSide_;
    }

    usize TileCount() const noexcept {
        return static_cast<usize>(tilesPerSide_) * tilesPerSide_;
    }

    BakeTexelRect TileAt(usize tile) const noexcept;

    // tile과 겹칠 수 있는 삼각형이다(번호 순서).
    Span<const uint32> TrianglesIn(const BakeTexelRect& tile) const noexcept {
        return tiles_->In(tile);
    }

    bool IsTwoSided(uint32 triangle) const noexcept {
        return trace_->IsTwoSided(instanceIndex_, triangle);
    }

    // 앞면 반구의 texel seed다. 라이트맵 표본과 같은 값이라 같은 점이 묻힌 점으로 빠진다.
    uint32 SeedAt(usize texel) const noexcept;

    BakePathStart StartOf(const BakeTexelPoint& point) const noexcept {
        return BakePathStartOf(point, component_, instance_->lod);
    }

    // point에서 target으로 가는 가림 광선이다. 시작점은 기하 법선 쪽으로 밀고, 양면이면 광원 쪽으로
    // 민다. 끝 거리는 민 점에서 다시 잰다(14.11.5절).
    BakeRay RayTo(const BakeShadowPoint& point, bool isTwoSided,
                  const BakeLightTarget& target) const noexcept;

private:
    const BakeScene* scene_;
    const BakeTileTriangles* tiles_;
    BakeBackend* backend_;
    BakeWorkSplitter* splitter_;
    const CancelToken* cancel_;
    Allocator* allocator_;
    const BakeTraceScene* trace_;
    uint32 instanceIndex_;
    const BakeInstance* instance_;
    uint32 resolution_;
    uint32 tilesPerSide_;
    uint32 component_;
    BakeTexelPointMaker maker_;
};

} // namespace rocks::ignis
