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
    // 자홍 상자로 감싸고 찍은 화면에서, 지형이 있어야 할 자리에 상자가 비친 픽셀 수다.
    rocks::uint32 gapPixels = 0;
    // 같은 화면에서 하늘이 보여야 할 픽셀 수와, 그 가운데 상자가 제대로 보인 수다.
    rocks::uint32 openPixels = 0;
    rocks::uint32 shellPixels = 0;
};

} // namespace sandbox::mountain
