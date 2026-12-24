#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// binding 하나를 푼 결과다.
// - bound: rootName이 비어 있지 않다(거짓이면 렌더러는 기본값을 읽는다).
// - particle: 입자 속성이다(ExplicitParticles, 또는 ImplicitFromSource이고 소스 모드 Particles).
// - parameterName: 완전한 이름이다. 입자는 "Particles.X", 이미터는 "<이미터 이름>.X", System·User는
//   rootName 그대로.
//
// 사용 예:
//   PlumeResolvedBinding resolved(allocator);
//   if (auto ok = PlumeResolveBinding(binding, mode, "Fire", resolved); ok && resolved.particle) {
//   ... }
//
// 수명: parameterName은 allocator에서 빌린다.
struct PlumeResolvedBinding {
    explicit PlumeResolvedBinding(Allocator& allocator) noexcept : parameterName(allocator) {
    }

    String parameterName;
    bool particle = false;
    bool bound = false;
};

} // namespace rocks
