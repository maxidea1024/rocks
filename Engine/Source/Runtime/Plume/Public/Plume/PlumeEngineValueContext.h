#pragma once

#include <Base/Types.h>
#include <Plume/PlumeEngineFrame.h>

namespace rocks {

// 엔진 값 하나를 읽는 문맥이다.
// - frame: 그 인스턴스의 프레임 값. 없으면 모든 값이 0이다.
// 수명: frame은 PlumeEngineValueBits 호출 동안만 유효하면 된다.
// - emitter: 값의 이미터 번호. 근원 이미터 번호가 있으면 그것, 없으면 스크립트가 속한 이미터(입자
//   스크립트), 시스템 스크립트면 −1이다. 이미터 값인데 −1이거나 범위 밖이면 0이다.
// - systemStage: 시스템 스크립트 실행인가(Engine.NumSystemInstances는 시스템 단계만, 입자 단계는 0
//   — UE는 시스템 문맥에만 묶는다).
struct PlumeEngineValueContext {
    const PlumeEngineFrame* frame = nullptr;
    int32 emitter = -1;
    bool systemStage = false;
};

} // namespace rocks
