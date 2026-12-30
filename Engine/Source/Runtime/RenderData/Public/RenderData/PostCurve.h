#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Curves/CurveTypes.h>

namespace rocks {
struct TangentCurve;
}

// 후처리 설정의 커브 값이다(Docs/Design/Renderer 51.3절 — UE UCurveFloat* 설정
// AutoExposureBiasCurve·LocalExposureHighlightContrastCurve·LocalExposureShadowContrastCurve).
// PostSettings는 lane packet으로 값 복사되므로 키 배열은 고정 용량(PostCurveMaxKeys)이다. present가
// 거짓이면 UE nullptr(커브 없음)이고, 참이면 TangentCurve와 같은 평가(기본값·앞·뒤 외삽·키 구간 —
// Curves EvaluateTangentCurveKeys)다.
//
// 사용 예:
//   auto curve = render::MakePostCurve(asset.curve);   // 키 16개 초과면 CapacityExceeded
//   if (curve) { view.post.autoExposureBiasCurve = curve.Value(); }
//   const float bias = render::EvaluatePostCurve(curve.Value(), ev, 0.0f);
namespace rocks::render {

// 커브 하나의 키 상한이다(51.3절).
inline constexpr uint32 PostCurveMaxKeys = 16;

struct PostCurve {
    // UE 커브 포인터가 null이 아닌가다.
    bool present = false;
    // 키가 없을 때의 값이 있는가와 그 값이다(UE FRichCurve::DefaultValue — TangentCurve
    // defaultValue).
    bool hasDefaultValue = false;
    float defaultValue = 0.0f;
    CurveExtrapolation preExtrapolation = CurveExtrapolation::Constant;
    CurveExtrapolation postExtrapolation = CurveExtrapolation::Constant;
    // 시간 오름차순 키 keyCount개다(유한 시간 — TangentCurve::Validate 규칙).
    uint32 keyCount = 0;
    TangentCurveKey keys[PostCurveMaxKeys]{};

    Span<const TangentCurveKey> Keys() const noexcept {
        return Span<const TangentCurveKey>(keys, keyCount);
    }
};

// TangentCurve를 PostCurve(present 참)로 바꾼다. 실패: 키가 PostCurveMaxKeys를 넘으면
// CapacityExceeded(51.3절 — 몰래 자르지 않는다).
ROCKS_RENDERDATA_API Result<PostCurve> MakePostCurve(const TangentCurve& curve) noexcept;

// time의 값이다. present가 거짓이면 fallback, 참이면 TangentCurve::Evaluate(time, fallback)와 같은
// 값이다.
ROCKS_RENDERDATA_API float EvaluatePostCurve(const PostCurve& curve, float time,
                                             float fallback) noexcept;

} // namespace rocks::render
