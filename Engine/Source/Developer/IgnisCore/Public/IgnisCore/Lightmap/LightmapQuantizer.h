#pragma once

#include <IgnisCore/Lightmap/LightmapQuantization.h>
#include <IgnisCore/Lightmap/LightmapTexelValue.h>
#include <IgnisCore/Lightmap/QuantizedLightmapTexel.h>

namespace rocks::ignis {

// 할당의 덮인 texel에서 계수마다의 최소와 최대다. 줄마다 따로 재서 줄 순서로 합치면 차례로 잰
// 것과 같다.
struct ROCKS_IGNISCORE_API LightmapTexelRange {
    // 빈 범위다(최소가 최대보다 크다).
    LightmapTexelRange() noexcept;

    // 덮이지 않은 texel은 세지 않는다.
    void Include(const LightmapTexelValue& texel) noexcept;
    void Merge(const LightmapTexelRange& other) noexcept;

    float minimum[LightmapCoefficientCount][LightmapCoefficientCount];
    float maximum[LightmapCoefficientCount][LightmapCoefficientCount];
};

// 할당 하나의 양자화다. QuantizeLightmap과 같은 결과를 texel마다 따로 구한다. 큰 할당을 줄로 나눌
// 때 쓴다(Docs/Design/Ignis 14.15.2절).
//
// 예:
//   LightmapTexelRange range;
//   for (const LightmapTexelValue& value : values) { range.Include(value); }
//   const LightmapQuantizer quantizer(range);
//   const QuantizedLightmapTexel texel = quantizer.Quantize(values[0]);
//
// 스레드: 만든 뒤에는 읽기만 하므로 함께 불러도 된다.
class ROCKS_IGNISCORE_API LightmapQuantizer {
public:
    explicit LightmapQuantizer(const LightmapTexelRange& range) noexcept;

    QuantizedLightmapTexel Quantize(const LightmapTexelValue& texel) const noexcept;

    // 런타임이 texel을 되돌리는 값이다.
    const LightmapQuantization& Restore() const noexcept {
        return restore_;
    }

private:
    Vec4 multiply_[LightmapCoefficientCount];
    Vec4 add_[LightmapCoefficientCount];
    LightmapQuantization restore_;
};

} // namespace rocks::ignis
