#pragma once

#include <Base/Types.h>

namespace rocks {

// provider가 한 번 묶일 때 내는 값 셋이다(UE UAIDataProvider_QueryParams의 FloatValue·IntValue·
// BoolValue — Docs/Design/AiRuntime 11.3절, AID67). 값 struct는 자기 형식의 칸을 읽는다.
//
// 사용 예:
//   AiDataProviderValues values;
//   values.floatValue = 2.5f;
//   values.intValue = 3;
//   values.boolValue = true;
struct AiDataProviderValues {
    float floatValue = 0.0f;
    int32 intValue = 0;
    bool boolValue = false;
};

} // namespace rocks
