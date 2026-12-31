#pragma once

#include <World/World.h>

namespace rocks {

// 이 World가 AI 시스템을 쓰는지다(WorldSettings::enableAiSystem — Docs/Design/WorldSettings 3.5절,
// UE AWorldSettings::IsAISystemEnabled). 꺼진 World에서는 behavior tree·blackboard·perception·환경
// 질의가 새로 시작되지 않는다. 직접 만든 AI 기능도 시작하기 전에 이 값을 본다.
//
// 사용 예:
//   if (!IsAiSystemEnabled(world)) { return Result<void>::Failure(ErrorCode::NotReady); }
//
// 스레드: World의 게임 스레드 전용이다.
inline bool IsAiSystemEnabled(const World& world) noexcept {
    return world.SettingsValues().enableAiSystem;
}

// 새 일을 맡길 AI Subsystem이다. AI가 꺼진 World이거나 호스트가 T를 넣지 않았으면 null이다.
// 이미 건 등록·질의를 푸는 쪽은 World::GetSubsystem<T>()를 쓴다. 등록한 뒤 맵이 바뀌어 AI가 꺼져도
// 풀 수 있어야 하기 때문이다.
//
// 사용 예:
//   if (auto* perception = FindActiveAiSubsystem<AiPerceptionSystem>(world)) {
//       (void)perception->RegisterSource(sense, actor);
//   }
template <class T>
T* FindActiveAiSubsystem(World& world) noexcept {
    return IsAiSystemEnabled(world) ? world.GetSubsystem<T>() : nullptr;
}

} // namespace rocks
