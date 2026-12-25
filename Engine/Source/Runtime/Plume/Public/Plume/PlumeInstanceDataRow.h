#pragma once

#include <Base/Types.h>

namespace rocks {

class ParticleBuffer;

// 시스템 인스턴스의 인스턴스 데이터셋 행이다(PlumeSystemInstance::InstanceDataRow — Docs/Design/
// Plume/10-Renderers/10.16-Pu7cLightGather.ko.md 10.16.2절). 렌더러 매개변수 리더가 인스턴스
// 속성(System·이미터 값)을 읽을 때 쓴다.
// - buffer: Running이면 묶음 InstanceData() 현재 버퍼, Paused면 PausedData() 현재 버퍼, 그 밖엔
//   nullptr.
// - row: buffer 안 행(buffer가 null이면 −1).
//
// 사용 예:
//   const PlumeInstanceDataRow at = instance.InstanceDataRow();
//   reader.Read(at.buffer, at.row, &instance.Frame(), &instance.Users(), indices, values);
//
// 수명: buffer는 묶음 Tick과 행을 빼거나 붙이는 API(PlumeSystemBatch::InstanceData 주석) 전까지만
// 유효하다.
struct PlumeInstanceDataRow {
    const ParticleBuffer* buffer = nullptr;
    int32 row = -1;
};

} // namespace rocks
