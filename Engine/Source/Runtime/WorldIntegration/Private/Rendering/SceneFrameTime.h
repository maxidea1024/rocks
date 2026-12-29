#pragma once

namespace rocks {

class World;

// 장면의 시간이다(초). view(ViewDesc)와 render target에 그리는 요청이 같은 값을 쓴다.
struct SceneFrameTime {
    // 월드 시계다(UE UWorld::GetTime()). pause에는 멈춘다.
    float time = 0.0f;
    float realTime = 0.0f;
    // UE DeltaTimeSeconds처럼 프레임 시간 범위로 자르고 시간 배율을 곱한 값이다(WorldSettings
    // 3.4.5절). pause에도 흐른다(UE LevelTick.cpp — pause는 TimeSeconds만 멈춘다). 그래서 pause
    // 중에도 자동 노출 적응이 이어진다.
    float deltaTime = 0.0f;
    float realDeltaTime = 0.0f;
};

SceneFrameTime MakeSceneFrameTime(const World& world) noexcept;

} // namespace rocks
