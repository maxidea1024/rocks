#pragma once

#include <Curves/TangentCurve.h>
#include <Object/AssetBoundsData.h>

namespace rocks {

// 커브 에셋을 읽기 전에 Component의 크기를 셈할 값이다(Docs/Design/WorldStreaming 2.5.1절).
// FloatCurveAsset의 커브 사본이고, CurveAssetTools의 RegisterCurveAssetTypeHooks가 만든다.
//
// 사용 예:
//   const auto* data = static_cast<const FloatCurveBoundsData*>(
//       source.FindData(curve.asset, GeneratedType<FloatCurveAsset>::Id()));
//   if (data != nullptr) { ... data->curve.TryGetValueRange() ... }
struct FloatCurveBoundsData final : AssetBoundsData {
    explicit FloatCurveBoundsData(Allocator& allocator) noexcept : curve(allocator) {
    }

    TangentCurve curve;
};

} // namespace rocks
