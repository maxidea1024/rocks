#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 입자 열이 아닌 값에 묶인 렌더러 layout 자리다(Sprite·Ribbon·Mesh·Light — Docs/Design/Plume/
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.5절). slot은 그 렌더러 slot enum의 값이다. 값은
// PlumeRendererParameterReader가 읽는다(10.16.2절). 렌더러 enabled binding(layout EnabledBinding)도
// 이 꼴이다(slot 0, 이름이 비었으면 없음).
//
// 사용 예:
//   for (const PlumeRendererParameterBinding& p : layout.ParameterBindings()) {
//       const auto slot = static_cast<PlumeLightLayoutSlot>(p.slot);
//   }
//
// 수명: name은 allocator에서 빌린다.
struct PlumeRendererParameterBinding {
    explicit PlumeRendererParameterBinding(Allocator& allocator) noexcept : name(allocator) {
    }

    uint32 slot = 0;
    // 풀린 완전한 이름이다(예: "User.LightColor"·"Fire.Radius").
    String name;
    // binding 타입이다(등록표에 없는 타입 이름이면 빈 타입 — 근원을 찾지 못해 기본값).
    PlumeTypeId type;
};

} // namespace rocks
