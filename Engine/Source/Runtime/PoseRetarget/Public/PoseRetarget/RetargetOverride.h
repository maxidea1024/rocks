#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 프로필이 바꾸는 step의 칸 하나다(Docs/Design/PoseRetarget 5.2절 — UE
// FRetargetOpPropertyOverride). 숫자, 참·거짓, 이름, 글자, 열거형 칸을 바꿀 수 있다. 벡터와 회전은
// 성분마다 적는다. 회전은 x, y, z, w를 모두 적는다. 목록의 길이, 에셋 참조, 화면에 보일 문구(Text),
// 읽기 전용 칸, 그리고 프로필이 찾는 데 쓰는 step의 name과 줄의 chain은 바꿀 수 없다.
//
//   왼팔의 IK를 반만 쓴다: step "IK", chain "arm_l", field "positionAlpha", value "0.5"
//   골반의 높이를 바꾼다:  step "Pelvis", chain "", field "settings.translationOffset.z", value "3"
ROCKS_STRUCT()
struct RetargetOverride {
    ROCKS_GENERATED_BODY()

    explicit RetargetOverride(Allocator& allocator) noexcept : field(allocator), value(allocator) {
    }

    // step이나 목표 step의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Override") Name step;
    // 적으면 field는 이 대상 사슬의 줄(settings.chains의 항목)에 있는 칸이다.
    ROCKS_PROPERTY(Edit, Category = "Override") Name chain;
    // 칸의 경로다. chain을 비우면 step에서 시작한다. 예: isEnabled, settings.alpha,
    // settings.pins[0].to.
    ROCKS_PROPERTY(Edit, Category = "Override") String field;
    // 새 값이다. 예: 0.5, off, leg_l.
    ROCKS_PROPERTY(Edit, Category = "Override") String value;
};

} // namespace rocks
