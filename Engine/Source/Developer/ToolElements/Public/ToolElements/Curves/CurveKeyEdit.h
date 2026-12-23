#pragma once

#include <Core/Optional.h>
#include <Curves/CurveKeyHandleTable.h>
#include <Curves/CurveTypes.h>

namespace rocks::ui {

// 키 하나의 모양 바꾸기다(UE FKeyAttributes). 값이 있는 칸만 바꾼다.
//
// 사용 예:
//   CurveKeyEdit edit;
//   edit.handle = key;
//   edit.leaveTangent = 2.0f;
//   (void)source.EditKeys({&edit, 1}, CurveChange::Final);
struct CurveKeyEdit {
    CurveKeyHandle handle;
    Optional<CurveInterp> interp{};
    Optional<CurveTangentMode> tangentMode{};
    Optional<CurveTangentWeight> tangentWeight{};
    Optional<float> arriveTangent{};
    Optional<float> leaveTangent{};
    Optional<float> arriveWeight{};
    Optional<float> leaveWeight{};
};

} // namespace rocks::ui
