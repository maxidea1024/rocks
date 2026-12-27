#pragma once

#include <Base/Types.h>

namespace rocks {

// SetUserPorts에 넘기는, User 포트 실행 객체를 바꾼 이유다(Docs/Design/Plume/09-DataPorts/
// 09.13-Pu8f2ArrayPorts.ko.md 9.13.5절).
// - Replace: override 객체를 바꿨다(UE SetDataInterface). 포트 데이터가 있는 인스턴스는 다시
//   초기화한다(실행·생성 대기면 ReInit 재설정, 일시정지면 그 자리에서 모든 포트).
// - ValuesOnly: 같은 override 객체의 값만 바꿨다(UE 배열 게임 API·DI 칸 바꾸기). 바뀐 근원이 모두
//   RefreshInPlace class면 그 근원의 포트 데이터만 다시 만든다(입자·나이·상태는 그대로). 하나라도
//   flag가 없으면 Replace와 같다.
//
// 사용 예:
//   (void)instance->SetUserPorts(ports, PlumeUserPortChange::ValuesOnly);
enum class PlumeUserPortChange : uint8 {
    Replace,
    ValuesOnly,
};

} // namespace rocks
