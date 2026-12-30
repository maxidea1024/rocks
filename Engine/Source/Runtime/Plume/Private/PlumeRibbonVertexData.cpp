#include <Plume/PlumeRibbonVertexData.h>

// Ribbon 정점 자료 배열 묶음이다(Docs/Design/Plume/10-Renderers/10.15-Pu7bRibbonVertexData.ko.md
// 10.15.2절).
namespace rocks {

PlumeRibbonVertexData::PlumeRibbonVertexData(Allocator& allocator) noexcept
    : segments(allocator), sortedIndices(allocator), ribbonIndices(allocator),
      tangentsAndDistances(allocator), ribbons(allocator), scratchOrder_(allocator),
      scratchKeys_(allocator) {
}

void PlumeRibbonVertexData::Clear() noexcept {
    segments.Clear();
    sortedIndices.Clear();
    ribbonIndices.Clear();
    tangentsAndDistances.Clear();
    ribbons.Clear();
    totalSegmentLength = 0.0f;
    averageSegmentLength = 0.0f;
    averageSegmentAngle = 0.0f;
    averageTwistAngle = 0.0f;
    averageWidth = 0.0f;
    scratchOrder_.Clear();
    scratchKeys_.Clear();
}

} // namespace rocks
