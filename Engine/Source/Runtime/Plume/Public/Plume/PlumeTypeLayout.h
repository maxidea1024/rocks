#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Plume/PlumeTypeClass.h>

namespace rocks {

// 타입의 값 표현이다(UE FNiagaraTypeLayoutInfo). 성분 offset은 값 byte 안 위치이고 종류마다 선언
// 순서다. 데이터셋 열은 float·int32·half 성분마다 하나다. 수명: 등록표가 프로세스 끝까지 가지므로
// Span은 계속 유효하다.
struct PlumeTypeLayout {
    PlumeTypeClass typeClass = PlumeTypeClass::GraphOnly;
    uint32 valueBytes = 0;     // 저장소 값 크기(객체·포트·그래프 전용은 0)
    uint32 valueAlignment = 1; // 저장소 값 정렬
    Span<const uint16> floatOffsets;
    Span<const uint16> int32Offsets;
    Span<const uint16> halfOffsets;

    // 데이터셋 열이 될 수 있는가(Numeric·Enum·Struct).
    constexpr bool IsDataSetType() const noexcept {
        return typeClass == PlumeTypeClass::Numeric || typeClass == PlumeTypeClass::Enum ||
               typeClass == PlumeTypeClass::Struct;
    }

    // 매개변수 저장소에 넣을 수 있는가(그래프 전용이 아님).
    constexpr bool IsStoreType() const noexcept {
        return typeClass != PlumeTypeClass::GraphOnly;
    }
};

} // namespace rocks
