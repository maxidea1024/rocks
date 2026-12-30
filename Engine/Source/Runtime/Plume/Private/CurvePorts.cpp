#include "PlumeCurvePortNames.h"

#include <Plume/ColorCurvePort.h>
#include <Plume/CurvePort.h>
#include <Plume/Vector2CurvePort.h>
#include <Plume/Vector4CurvePort.h>
#include <Plume/VectorCurvePort.h>

// 커브 포트 다섯의 성분 커브·이름이다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md
// 9.11.2절 테이블).
namespace rocks {

uint32 CurvePort::Curves(const TangentCurve* (&out)[PlumeCurveMaxComponents]) const noexcept {
    out[0] = &curve;
    return plume_curve_ports::CurveNames.components;
}

uint32 CurvePort::MutableCurves(TangentCurve* (&out)[PlumeCurveMaxComponents]) noexcept {
    out[0] = &curve;
    return plume_curve_ports::CurveNames.components;
}

StringView CurvePort::DefaultExposedName() const noexcept {
    return plume_curve_ports::CurveNames.exposedName;
}

StringView CurvePort::SampleFunctionName() const noexcept {
    return plume_curve_ports::CurveNames.function;
}

uint32
Vector2CurvePort::Curves(const TangentCurve* (&out)[PlumeCurveMaxComponents]) const noexcept {
    out[0] = &xCurve;
    out[1] = &yCurve;
    return plume_curve_ports::Vector2Names.components;
}

uint32 Vector2CurvePort::MutableCurves(TangentCurve* (&out)[PlumeCurveMaxComponents]) noexcept {
    out[0] = &xCurve;
    out[1] = &yCurve;
    return plume_curve_ports::Vector2Names.components;
}

StringView Vector2CurvePort::DefaultExposedName() const noexcept {
    return plume_curve_ports::Vector2Names.exposedName;
}

StringView Vector2CurvePort::SampleFunctionName() const noexcept {
    return plume_curve_ports::Vector2Names.function;
}

uint32 VectorCurvePort::Curves(const TangentCurve* (&out)[PlumeCurveMaxComponents]) const noexcept {
    out[0] = &xCurve;
    out[1] = &yCurve;
    out[2] = &zCurve;
    return plume_curve_ports::VectorNames.components;
}

uint32 VectorCurvePort::MutableCurves(TangentCurve* (&out)[PlumeCurveMaxComponents]) noexcept {
    out[0] = &xCurve;
    out[1] = &yCurve;
    out[2] = &zCurve;
    return plume_curve_ports::VectorNames.components;
}

StringView VectorCurvePort::DefaultExposedName() const noexcept {
    return plume_curve_ports::VectorNames.exposedName;
}

StringView VectorCurvePort::SampleFunctionName() const noexcept {
    return plume_curve_ports::VectorNames.function;
}

uint32
Vector4CurvePort::Curves(const TangentCurve* (&out)[PlumeCurveMaxComponents]) const noexcept {
    out[0] = &xCurve;
    out[1] = &yCurve;
    out[2] = &zCurve;
    out[3] = &wCurve;
    return plume_curve_ports::Vector4Names.components;
}

uint32 Vector4CurvePort::MutableCurves(TangentCurve* (&out)[PlumeCurveMaxComponents]) noexcept {
    out[0] = &xCurve;
    out[1] = &yCurve;
    out[2] = &zCurve;
    out[3] = &wCurve;
    return plume_curve_ports::Vector4Names.components;
}

StringView Vector4CurvePort::DefaultExposedName() const noexcept {
    return plume_curve_ports::Vector4Names.exposedName;
}

StringView Vector4CurvePort::SampleFunctionName() const noexcept {
    return plume_curve_ports::Vector4Names.function;
}

uint32 ColorCurvePort::Curves(const TangentCurve* (&out)[PlumeCurveMaxComponents]) const noexcept {
    out[0] = &redCurve;
    out[1] = &greenCurve;
    out[2] = &blueCurve;
    out[3] = &alphaCurve;
    return plume_curve_ports::ColorNames.components;
}

uint32 ColorCurvePort::MutableCurves(TangentCurve* (&out)[PlumeCurveMaxComponents]) noexcept {
    out[0] = &redCurve;
    out[1] = &greenCurve;
    out[2] = &blueCurve;
    out[3] = &alphaCurve;
    return plume_curve_ports::ColorNames.components;
}

StringView ColorCurvePort::DefaultExposedName() const noexcept {
    return plume_curve_ports::ColorNames.exposedName;
}

StringView ColorCurvePort::SampleFunctionName() const noexcept {
    return plume_curve_ports::ColorNames.function;
}

} // namespace rocks
