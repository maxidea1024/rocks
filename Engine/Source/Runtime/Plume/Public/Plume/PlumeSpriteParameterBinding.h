#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeSpriteLayoutSlot.h>

namespace rocks {

// 입자 열이 아닌 값에 묶인 Sprite 자리다(System·User·이미터 값 — 값 읽기는 PU6c).
//
// 사용 예:
//   for (const PlumeSpriteParameterBinding& p : layout.ParameterBindings()) { Lookup(p.name); }
//
// 수명: name은 allocator에서 빌린다.
struct PlumeSpriteParameterBinding {
    explicit PlumeSpriteParameterBinding(Allocator& allocator) noexcept : name(allocator) {
    }

    PlumeSpriteLayoutSlot slot = PlumeSpriteLayoutSlot::Position;
    // 풀린 완전한 이름이다(예: "User.Tint"·"Fire.Color").
    String name;
};

} // namespace rocks
