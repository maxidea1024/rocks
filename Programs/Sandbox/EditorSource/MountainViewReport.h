#pragma once

#include "MountainLayer.h"
#include "ShowcasePicture.h"

#include <Base/Types.h>

namespace sandbox::mountain {

// 화면 하나를 재서 얻은 값이다.
struct MountainViewReport {
    // 한 layer가 거의 전부인 칸을 모은 색이다.
    struct LayerColor {
        rocks::uint32 count = 0;
        double mean[ShowcasePicture::ColorChannels] = {};
    };

    // 화면에서 지형이 차지하는 비율과, 지형 안에서 layer가 차지하는 비율이다(weight의 합).
    double groundShare = 0.0;
    double layerShares[MountainLayerCount] = {};
    LayerColor colors[MountainLayerCount];
    // 지형 아래에 깐 자홍 판이 비친 픽셀 수다.
    rocks::uint32 gapPixels = 0;
};

} // namespace sandbox::mountain
