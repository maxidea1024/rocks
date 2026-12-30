#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueView.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

namespace rocks {

// pose와 함께 흐르는 애니메이션 속성을 rig의 노드가 읽고 쓰는 길이다(Docs/Design/ControlRig
// 17.7절). ControlRig 모듈은 pose를 모르므로 rig를 돌리는 쪽이 구현해 RigExecuteInput에 준다.
//
// 속성은 (본, 이름, 타입)마다 하나다. 본은 ControlRigBones의 번호이고 소켓이 아니다. 이름은 비어
// 있지 않다. 타입은 value의 핀 타입으로 고른다: Float, Int, Vec3, Quaternion, Transform. 글은 따로
// 읽고 쓴다.
//
// 스레드: rig를 실행하는 스레드만 부른다.
class RigAttributeAccess {
public:
    RigAttributeAccess(const RigAttributeAccess&) = delete;
    RigAttributeAccess& operator=(const RigAttributeAccess&) = delete;

    // 거짓이면 그런 속성이 없는 것이고 value는 그대로다.
    virtual bool Read(uint32 bone, Name name, const RigValueSlot& value) const noexcept = 0;
    // text는 이 속성을 쓰거나 실행이 끝날 때까지 유효하다.
    virtual bool ReadText(uint32 bone, Name name, StringView& text) const noexcept = 0;

    // 넣거나 바꾼다. 이어지는 읽기가 이 값을 본다. 수는 float의 범위 안이고 회전의 길이는 1이다.
    // 오류: 할당 실패. 그때 속성은 그대로다.
    virtual Result<void> Write(uint32 bone, Name name, const RigValueView& value) noexcept = 0;
    virtual Result<void> WriteText(uint32 bone, Name name, StringView text) noexcept = 0;

protected:
    RigAttributeAccess() noexcept = default;
    ~RigAttributeAccess() noexcept = default;
};

} // namespace rocks
