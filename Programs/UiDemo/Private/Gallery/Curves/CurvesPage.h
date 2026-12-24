#pragma once

#include "../GalleryGrid.h"
#include "CurveSampleData.h"

#include <Core/Memory/UniquePtr.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <ToolElements/Distributions/DistributionValueBox.h>

// 곡선 탭이다(Docs/Design/UiToolkit 53.12.9절). 행: 곡선 화면(도구 막대·키 칸), 칸을 나눈 보기,
// 그라데이션 편집기, 분포 값 칸 넷. 위의 두 곡선 화면은 같은 곡선을 보므로 한쪽에서 고치면 다른
// 쪽도 바뀐다. 분포 칸의 곡선 미리보기를 누르면 그 곡선이 맨 위 화면에 더해진다.
namespace rocks::ui::gallery {

inline constexpr usize DistributionSampleCount = 4;

struct CurvesPage {
    // 화면들이 빌린 값이다. 맨 앞에 두어 화면(root 이하)보다 나중에 풀린다.
    UniquePtr<CurveSampleData> data;
    SharedPtr<Element> root;
    UniquePtr<GalleryGrid> grid;
    SharedPtr<CurveView> curves;
    SharedPtr<CurveView> stacked;
    SharedPtr<GradientEditor> gradient;
    // 수명·속도·크기·색의 차례다.
    SharedPtr<DistributionValueBox> distributions[DistributionSampleCount];
};

Result<CurvesPage> BuildCurvesPage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
