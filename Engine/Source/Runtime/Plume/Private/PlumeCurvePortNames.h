#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 커브 포트 다섯의 이름 글이다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.2절
// — UE 글자 그대로, PUD272). class·서술·실행 객체가 같은 글을 쓴다.
namespace rocks::plume_curve_ports {

struct CurvePortNames {
    // 포트 class 이름 = Plume 타입 이름(PUD244).
    StringView type;
    // 포트 함수 이름(UE SampleCurveName).
    StringView function;
    // 출력 Plume 타입 이름.
    StringView output;
    // 호출 노드의 멤버 포트 핀(UE Sig.Inputs[0] 이름).
    StringView memberPin;
    // exposedName이 빌 때의 이름(UE 생성자 ExposedName).
    StringView exposedName;
    uint32 components = 0;
};

inline constexpr CurvePortNames CurveNames{"CurvePort", "SampleCurve", "float",
                                           "Curve",     "Float Curve", 1};
inline constexpr CurvePortNames Vector2Names{"Vector2CurvePort", "SampleVector2DCurve", "vec2",
                                             "Vector2DCurve",    "Vector2 Curve",       2};
inline constexpr CurvePortNames VectorNames{"VectorCurvePort", "SampleVectorCurve", "vec3",
                                            "VectorCurve",     "Vector3 Curve",     3};
inline constexpr CurvePortNames Vector4Names{"Vector4CurvePort", "SampleColorCurve", "color",
                                             "Vector4Curve",     "Vector4 Curve",    4};
inline constexpr CurvePortNames ColorNames{"ColorCurvePort", "SampleColorCurve", "color",
                                           "ColorCurve",     "Color Curve",      4};

inline constexpr const CurvePortNames* AllNames[] = {&CurveNames, &Vector2Names, &VectorNames,
                                                     &Vector4Names, &ColorNames};

} // namespace rocks::plume_curve_ports
