#pragma once

#include <Base/Types.h>
#include <TextureGraphTools/TextureImage.h>

namespace rocks::editor {

inline constexpr uint32 TextureHistogramBins = 128;
inline constexpr uint32 TextureHistogramChannels = 3;

// 그림의 값 분포다(Docs/Design/TextureGraph.ko.md 7.3절). 칸은 0–1을 고르게 나눈다. 그 밖의 값은 끝
// 칸에 센다.
struct TextureHistogram {
    uint32 counts[TextureHistogramChannels][TextureHistogramBins] = {};
    // 빨강, 초록, 파랑을 통틀은 값이다. 자르지 않은 값이라 1을 넘을 수 있다.
    float minimum = 0.0f;
    float maximum = 0.0f;
    // 밝기의 평균이다.
    float average = 0.0f;
    // 센 화소 수다. 0이면 그림이 없다.
    uint32 texels = 0;
};

// image의 분포다. 유한하지 않은 값은 0으로 센다.
//
// 사용 예:
//   histogramView->Show(MeasureTextureHistogram(image));
TextureHistogram MeasureTextureHistogram(const texturegraph::TextureImage& image) noexcept;

} // namespace rocks::editor
