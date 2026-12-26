#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>
#include <Plume/CurvePortBase.h>

namespace rocks {

// 빨강·초록·파랑·알파 커브 넷의 커브 포트다(UE UNiagaraDataInterfaceColorCurve).
// 설계: Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.2절. 함수 SampleColorCurve(X
// float → Value color), 멤버 핀 "ColorCurve", exposedName 기본값 "Color Curve"이다. 키 없는 성분의
// 표본은 그 커브의 기본값(없으면 0)이다.
//
// 사용 예:
//   (void)redCurve.TryAddKey(0.0f, 1.0f);
//   (void)redCurve.TryAddKey(1.0f, 0.0f);
ROCKS_CLASS()
class ROCKS_PLUME_API ColorCurvePort final : public CurvePortBase {
    ROCKS_GENERATED_BODY()

public:
    explicit ColorCurvePort(Allocator& allocator) noexcept
        : CurvePortBase(allocator), redCurve(allocator), greenCurve(allocator),
          blueCurve(allocator), alphaCurve(allocator) {
    }

    uint32 Curves(const TangentCurve* (&out)[PlumeCurveMaxComponents]) const noexcept override;
    uint32 MutableCurves(TangentCurve* (&out)[PlumeCurveMaxComponents]) noexcept override;
    StringView DefaultExposedName() const noexcept override;

    ROCKS_PROPERTY() TangentCurve redCurve;
    ROCKS_PROPERTY() TangentCurve greenCurve;
    ROCKS_PROPERTY() TangentCurve blueCurve;
    ROCKS_PROPERTY() TangentCurve alphaCurve;

protected:
    StringView SampleFunctionName() const noexcept override;
};

} // namespace rocks
