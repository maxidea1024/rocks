#pragma once

#include "TextureNodeCall.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 화소 계산의 공용 조각이다(Docs/Design/TextureGraph.ko.md 6.1절).
namespace rocks::texturegraph {

// 1x1 그림이면 어느 자리에서나 같은 색을 주는 읽기다.
class TexturePixelReader {
public:
    explicit TexturePixelReader(const TextureImage& image) noexcept
        : texels_(image.Texels().Data()), columnStep_(image.IsConstant() ? 0 : 1),
          rowStep_(image.IsConstant() ? 0 : image.Width()) {
    }

    const LinearColor& At(usize x, usize y) const noexcept {
        return texels_[y * rowStep_ + x * columnStep_];
    }

private:
    const LinearColor* texels_;
    usize columnStep_;
    usize rowStep_;
};

// 값을 [0, 1]로 자른다. NaN은 0이다.
inline float Saturate(float value) noexcept {
    return value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;
}

// 값의 소수 부분이다([0, 1)). 그림 밖의 좌표를 반복시킨다. 유한하지 않으면 0이다.
inline float WrapUnit(float value) noexcept {
    const float wrapped = value - platform::PlatformMath::Floor(value);
    return wrapped >= 0.0f && wrapped < 1.0f ? wrapped : 0.0f;
}

// 화소마다 shade(x, y)의 색인 그림을 out에 만든다. shade는 여러 스레드에서 동시에 부른다.
template <typename Shade>
Result<void> ShadeTexture(const TextureNodeCall& call, TextureImage& out, Shade&& shade) noexcept {
    if (auto sized = out.TryAllocate(call.width, call.height); !sized) {
        return sized;
    }

    return call.rows->Run(call.height, [&](usize begin, usize end) noexcept {
        for (usize y = begin; y < end; ++y) {
            LinearColor* row = out.Row(static_cast<uint32>(y));
            for (uint32 x = 0; x < call.width; ++x) {
                row[x] = shade(x, static_cast<uint32>(y));
            }
        }
    });
}

// 입력이 모두 색 하나면 결과도 색 하나다. 그 밖에는 화소마다 shade(x, y)다.
template <typename Shade>
Result<void> ShadeTextureInputs(const TextureNodeCall& call, TextureImage& out,
                                Shade&& shade) noexcept {
    for (const TextureImage* image : call.images) {
        if (image != nullptr && !image->IsConstant()) {
            return ShadeTexture(call, out, shade);
        }
    }

    return out.TrySetConstant(shade(0, 0));
}

// 화소마다 shade(u, v)의 색인 그림을 만든다. 좌표는 화소 가운데이고 [0, 1]이다.
template <typename Shade>
Result<void> ShadeTextureUv(const TextureNodeCall& call, TextureImage& out,
                            Shade&& shade) noexcept {
    const float stepU = 1.0f / static_cast<float>(call.width);
    const float stepV = 1.0f / static_cast<float>(call.height);
    return ShadeTexture(call, out, [&](uint32 x, uint32 y) noexcept {
        return shade((static_cast<float>(x) + 0.5f) * stepU,
                     (static_cast<float>(y) + 0.5f) * stepV);
    });
}

// 회색 그림의 색이다.
constexpr LinearColor GrayColor(float value) noexcept {
    return LinearColor(value, value, value, 1.0f);
}

// (u, v)의 색을 네 화소에서 이어 읽는다. 그림은 반복된다.
inline LinearColor SampleTextureWrapped(const TextureImage& image, float u, float v) noexcept {
    if (image.IsConstant()) {
        return image.At(0, 0);
    }

    using platform::PlatformMath;
    const auto width = static_cast<int32>(image.Width());
    const auto height = static_cast<int32>(image.Height());
    const float x = WrapUnit(u) * static_cast<float>(width) - 0.5f;
    const float y = WrapUnit(v) * static_cast<float>(height) - 0.5f;
    const float floorX = PlatformMath::Floor(x);
    const float floorY = PlatformMath::Floor(y);
    // 좌표가 [-1, 크기)이므로 한 번 더하거나 빼면 그림 안이다.
    const auto left = static_cast<int32>(floorX);
    const auto top = static_cast<int32>(floorY);
    const auto x0 = static_cast<uint32>(left < 0 ? left + width : left);
    const auto y0 = static_cast<uint32>(top < 0 ? top + height : top);
    const auto x1 = static_cast<uint32>(left + 1 >= width ? 0 : left + 1);
    const auto y1 = static_cast<uint32>(top + 1 >= height ? 0 : top + 1);
    const float alphaX = x - floorX;
    const float alphaY = y - floorY;
    const LinearColor upper = image.At(x0, y0) * (1.0f - alphaX) + image.At(x1, y0) * alphaX;
    const LinearColor lower = image.At(x0, y1) * (1.0f - alphaX) + image.At(x1, y1) * alphaX;
    return upper * (1.0f - alphaY) + lower * alphaY;
}

} // namespace rocks::texturegraph
