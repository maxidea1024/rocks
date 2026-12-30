#pragma once

#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 효과 컴포넌트에 넣은 World 객체 값 하나다(Docs/Design/Plume/09-DataPorts/
// 09.15-Pu8f4ExportPort.ko.md 9.15.4절 개정 166 — EffectComponent::SetWorldObject). 실행 전용이고
// 반사·저장하지 않는다(World 객체 handle은 저장할 수 없다).
struct EffectWorldObject {
    // 넣은 이름(World name pool 토큰 — 선언을 알면 선언 이름, "User." 앞붙임·대소문자 무시
    // 비교)이다.
    Name name{};
    // 컴포넌트 World Registry의 handle이다(빈 handle은 "객체 없음" World 값 — 약한 handle).
    ObjectHandle object{};
};

} // namespace rocks
