#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>
#include <Plume/CurvePortBase.h>

namespace rocks {

// x·y·z 커브 셋의 커브 포트다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.2절,
// UE UNiagaraDataInterfaceVectorCurve). 함수 SampleVectorCurve(X float → Value vec3), 멤버 핀
// "VectorCurve", exposedName 기본값 "Vector3 Curve"이다. 키 없는 성분의 표본은 그 커브의
// 기본값(없으면 0)이다.
//
// 사용 예:
//   (void)xCurve.TryAddKey(0.0f, 1.0f);
//   (void)xCurve.TryAddKey(1.0f, 0.0f);
ROCKS_CLASS()
class ROCKS_PLUME_API VectorCurvePort final : public CurvePortBase {
    ROCKS_GENERATED_BODY()

public:
    explicit VectorCurvePort(Allocator& allocator) noexcept
        : CurvePortBase(allocator), xCurve(allocator), yCurve(allocator), zCurve(allocator) {
    }

    uint32 Curves(const TangentCurve* (&out)[PlumeCurveMaxComponents]) const noexcept override;
    uint32 MutableCurves(TangentCurve* (&out)[PlumeCurveMaxComponents]) noexcept override;
    StringView DefaultExposedName() const noexcept override;

    ROCKS_PROPERTY() TangentCurve xCurve;
    ROCKS_PROPERTY() TangentCurve yCurve;
    ROCKS_PROPERTY() TangentCurve zCurve;

protected:
    StringView SampleFunctionName() const noexcept override;
};

} // namespace rocks
