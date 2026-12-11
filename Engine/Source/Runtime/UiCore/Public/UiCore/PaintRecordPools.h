#pragma once

#include <Core/Containers/Span.h>
#include <UiCore/ClipZone.h>
#include <UiCore/GlassPaint.h>
#include <UiCore/PaintPoint.h>

namespace rocks::ui {

// 기록(PaintBox)이 가리키는 PaintList 풀들이다. 선·삼각형 기록은 points의 [pointOffset,
// pointOffset + pointCount)를, 유리 기록은 glass[glassIndex]를, stencil clip 기록은 clipZones의
// [clipZoneFirst, clipZoneFirst + clipZoneCount)를 가리킨다(PaintList::Pools).
struct PaintRecordPools {
    Span<const PaintPoint> points{};
    Span<const GlassPaint> glass{};
    Span<const ClipZone> clipZones{};
};

} // namespace rocks::ui
