// 지형 한쪽을 선 너머로 옮기는 식(Docs/Design/Terrain 8.9.7절 — UE
// LandscapeEdModeMirrorTool.cpp:316–514·562–640).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSculptMath.h"

#include <Core/Math/MathUtility.h>
#include <TerrainTools/Sculpt/TerrainMirror.h>

namespace rocks {

using namespace terrain_sculpt_math;

Optional<TerrainMirror> TerrainMirror::Of(TerrainMirrorOperation operation, int32 blendWidth,
                                          Vec2d point, const IntRect& extent) noexcept {
    const bool splitsX = SplitsX(operation);
    const double place = splitsX ? point.x : point.y;
    const int32 low = splitsX ? extent.min.x : extent.min.y;
    const int32 high = (splitsX ? extent.max.x : extent.max.y) - 1;
    // 정수로 바꾸기 전에 거른다. NaN도 여기서 걸린다.
    if (extent.IsEmpty() ||
        !(place > static_cast<double>(low) && place < static_cast<double>(high))) {
        return {};
    }

    TerrainMirror mirror;
    mirror.operation_ = operation;
    mirror.extent_ = extent;
    mirror.line_ = static_cast<int32>(math::Floor(place + 0.5));
    if (mirror.line_ <= low || mirror.line_ >= high) {
        return {};
    }

    mirror.blendWidth_ =
        math::Clamp(blendWidth, 0, math::Max(high - mirror.line_, mirror.line_ - low));
    return mirror;
}

bool TerrainMirror::SplitsX(TerrainMirrorOperation operation) noexcept {
    return operation == TerrainMirrorOperation::MinusXToPlusX ||
           operation == TerrainMirrorOperation::PlusXToMinusX ||
           operation == TerrainMirrorOperation::RotateMinusXToPlusX ||
           operation == TerrainMirrorOperation::RotatePlusXToMinusX;
}

bool TerrainMirror::GoesPositive(TerrainMirrorOperation operation) noexcept {
    return operation == TerrainMirrorOperation::MinusXToPlusX ||
           operation == TerrainMirrorOperation::MinusYToPlusY ||
           operation == TerrainMirrorOperation::RotateMinusXToPlusX ||
           operation == TerrainMirrorOperation::RotateMinusYToPlusY;
}

bool TerrainMirror::Rotates(TerrainMirrorOperation operation) noexcept {
    return operation >= TerrainMirrorOperation::RotateMinusXToPlusX;
}

IntRect TerrainMirror::TargetRect() const noexcept {
    IntRect rect = extent_;
    int32& min = SplitsX(operation_) ? rect.min.x : rect.min.y;
    int32& max = SplitsX(operation_) ? rect.max.x : rect.max.y;
    if (GoesPositive(operation_)) {
        min = math::Max(min, line_ - blendWidth_);
    } else {
        max = math::Min(max, line_ + blendWidth_ + 1);
    }

    return rect;
}

IntRect TerrainMirror::ReadRect() const noexcept {
    const IntRect target = TargetRect();
    const IntVec2 first = Source(target.min);
    const IntVec2 last = Source(IntVec2(target.max.x - 1, target.max.y - 1));
    const IntVec2 low(math::Min(first.x, last.x), math::Min(first.y, last.y));
    const IntVec2 high(math::Max(first.x, last.x) + 1, math::Max(first.y, last.y) + 1);
    return IntRect(IntVec2(math::Max(extent_.min.x, math::Min(target.min.x, low.x)),
                           math::Max(extent_.min.y, math::Min(target.min.y, low.y))),
                   IntVec2(math::Min(extent_.max.x, math::Max(target.max.x, high.x)),
                           math::Min(extent_.max.y, math::Max(target.max.y, high.y))));
}

IntVec2 TerrainMirror::Source(IntVec2 vertex) const noexcept {
    IntVec2 source = vertex;
    const bool splitsX = SplitsX(operation_);
    (splitsX ? source.x : source.y) = 2 * line_ - (splitsX ? vertex.x : vertex.y);
    if (!Rotates(operation_)) {
        return source;
    }

    if (splitsX) {
        source.y = extent_.min.y + extent_.max.y - 1 - vertex.y;
    } else {
        source.x = extent_.min.x + extent_.max.x - 1 - vertex.x;
    }

    return source;
}

float TerrainMirror::Amount(IntVec2 vertex) const noexcept {
    const int32 distance = Distance(vertex);
    if (distance < -blendWidth_) {
        return 0.0f;
    }

    if (distance > blendWidth_) {
        return 1.0f;
    }

    const double part =
        static_cast<double>(distance + blendWidth_ + 1) / static_cast<double>(2 * blendWidth_ + 2);
    return static_cast<float>(0.5 - 0.5 * math::Cos(math::Pi<double> * part));
}

uint16 TerrainMirror::Blend(uint16 own, uint16 source, float amount) noexcept {
    const float blended = SculptLerp(static_cast<float>(own), static_cast<float>(source), amount);
    return static_cast<uint16>(SculptClampHeight(math::Floor(blended + 0.5f)));
}

int32 TerrainMirror::Distance(IntVec2 vertex) const noexcept {
    const int32 offset = (SplitsX(operation_) ? vertex.x : vertex.y) - line_;
    return GoesPositive(operation_) ? offset : -offset;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
