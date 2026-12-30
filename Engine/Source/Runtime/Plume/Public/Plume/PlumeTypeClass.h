#pragma once

#include <Base/Types.h>

namespace rocks {

// 타입 종류다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.8.1절).
enum class PlumeTypeClass : uint8 {
    // float·half·int32 성분 묶음(float·vec·color·quat·matrix·position·int·bool·id·randInfo).
    Numeric,
    // 사용자 enum(int32 성분 하나).
    Enum,
    // 사용자 단순 struct(성분을 펼친다).
    Struct,
    // double 값. 매개변수 저장소 전용이다(데이터셋 열이 될 수 없다).
    Double,
    // 객체 참조(object·material·staticMesh·texture·renderTarget). 저장소의 객체 slot이다.
    Object,
    // 데이터 포트. 저장소의 포트 slot이다.
    DataPort,
    // 그래프 핀 전용(parameterMap·genericNumeric·wildcard). 저장소에도 넣을 수 없다.
    GraphOnly
};

} // namespace rocks
