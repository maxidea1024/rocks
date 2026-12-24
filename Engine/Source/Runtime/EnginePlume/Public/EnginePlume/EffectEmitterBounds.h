#pragma once

#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 효과 컴포넌트의 이미터 고정 경계 항목이다(Docs/Design/Plume/08-Simulation/
// 08.23-Pu5h3cPhaseSoloTime.ko.md PUD187 — UE UNiagaraComponent EmitterOverrideInfos). 반사하지
// 않는 컴포넌트 표에 남아 새 인스턴스를 만들 때 이름이 같은 이미터(ASCII 대소문자 무시) 모두에
// 들어간다.
// - emitter: 이미터 이름(compiled 이미터 name과 비교).
// - bounds: 고정 경계(유한, min ≤ max — 넣기 전에 검사한다).
//
// 사용 예(컴포넌트 안 — 바깥은 EffectComponent::SetEmitterFixedBounds를 쓴다):
//   EffectEmitterBounds entry(allocator);
//   (void)entry.emitter.TryAssign("Sparks");
//   entry.bounds = Box<double>{Vec3d(-50.0, -50.0, -50.0), Vec3d(50.0, 50.0, 50.0)};
//
// 수명: 컴포넌트가 쥐고, 컴포넌트가 없어질 때 함께 없어진다.
struct EffectEmitterBounds {
    explicit EffectEmitterBounds(Allocator& allocator) noexcept : emitter(allocator) {
    }

    String emitter;
    Box<double> bounds;
};

} // namespace rocks
