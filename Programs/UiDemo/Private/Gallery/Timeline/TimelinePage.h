#pragma once

#include "../GalleryGrid.h"
#include "TimelineSampleTracks.h"

#include <Core/Memory/UniquePtr.h>
#include <Curves/TangentCurve.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/Curves/TangentCurveSource.h>
#include <ToolElements/Time/TimeRuler.h>
#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TrackLaneView.h>

// 타임라인 탭이다(Docs/Design/UiToolkit 53.12.8절). 눈금 줄, 트랙 화면, 곡선 화면이 TimeScale
// 하나를 함께 본다. 한 곳에서 확대하거나 현재 시간을 옮기면 셋이 같이 바뀐다. 아래 단추는 시간
// 글자의 형식을 바꾼다.
namespace rocks::ui::gallery {

struct TimelineSampleData {
    explicit TimelineSampleData(Allocator& allocator) noexcept;

    TimelineSampleTracks tracks;
    TangentCurve heightCurve;
    TangentCurveSource height;
};

struct TimelinePage {
    // 화면들이 빌린 자료다. 맨 앞에 두어 화면(root 이하)보다 나중에 풀린다.
    UniquePtr<TimelineSampleData> data;
    SharedPtr<Element> root;
    UniquePtr<GalleryGrid> grid;
    SharedPtr<TimeScale> scale;
    SharedPtr<TimeRuler> ruler;
    SharedPtr<TrackLaneView> lanes;
    SharedPtr<CurveView> curves;
};

Result<TimelinePage> BuildTimelinePage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
