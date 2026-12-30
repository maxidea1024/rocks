#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// PlumeResolveParameterBinding 결과다(Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md
// 10.14.4절).
// - name: 풀린 완전한 이름("User.X"·"<이미터>.X"·static 변수 이름).
// - bound: 이름이 있는가(거짓이면 기본값 — UE IsSetToDefault).
//
// 사용 예:
//   PlumeResolvedParameterBinding resolved(allocator);
//   if (auto made = PlumeResolveParameterBinding(binding, "Fire", resolved); !made) { ... }
//
// 수명: name은 allocator에서 빌린다.
struct PlumeResolvedParameterBinding {
    explicit PlumeResolvedParameterBinding(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    bool bound = false;
};

} // namespace rocks
