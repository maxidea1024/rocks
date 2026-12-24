#pragma once

#include <EnginePlume/EffectPoolMethod.h>

namespace rocks {

// 효과 생성 함수(SpawnEffectAt·SpawnEffectAttached)의 공통 선택이다(Docs/Design/Plume/
// 08-Simulation/08.24-Pu5h4SpawnFunctions.ko.md 8.24.1절 — UE 생성 함수 인자 넷).
//
// 사용 예(한 번 재생하고 스스로 없어지는 효과 — 기본값):
//   auto spawned = SpawnEffectAt(world, explosion, at);
// 사용 예(나중에 켤 효과):
//   EffectSpawnOptions options;
//   options.autoActivate = false;
//   auto spawned = SpawnEffectAt(world, smoke, at, options);
struct EffectSpawnOptions {
    // 완료하면 컴포넌트를 없앤다(SpawnEffectAt의 효과 Actor도 함께 — PUD192).
    bool autoDestroy = true;
    // 만든 뒤 바로 Activate(true)를 부른다.
    bool autoActivate = true;
    // 풀 방식이다(EffectPoolMethod — ManualRelease는 Unsupported).
    EffectPoolMethod poolMethod = EffectPoolMethod::None;
    // 거리·수 사전 컬링이다(PU12 전까지 늘 통과한다).
    bool preCullCheck = true;
};

} // namespace rocks
