#pragma once

#include <Core/Memory/Allocator.h>
#include <Engine/Engine.h>

namespace rocks {

class RenderSceneConnection;

// 렌더 장면 연결을 엔진에 거는 자리다(Docs/Design/Renderer 23.7절 RS0b4b). 호스트가 렌더 lane과
// 자원 캐시로 RenderSceneConnection을 만들어 Attach하면, 그 뒤 초기화되는 월드의
// RenderSceneSubsystem이 연결에 등록된다. 연결이 없으면 월드 장면은 무동작이다(서버·도구).
//
// 사용 예(호스트 — EngineLoopHooks::OnSubsystemsReady. 기본 맵은 그 뒤 OnEngineReady에서 열리므로
// Engine::Initialize가 돌아온 뒤에 붙이면 늦다):
//   engine.GetSubsystem<RenderSceneEngineSubsystem>()->Attach(&connection);
//   // 종료: 월드 파괴 뒤 Attach(nullptr)
//
// 스레드: 게임 lane 전용이다. 수명: 연결은 Attach한 동안 산다(월드 서브시스템이 포인터를 잡는다 —
// 모든 월드를 부순 뒤 뗀다).
class ROCKS_WORLDINTEGRATION_API RenderSceneEngineSubsystem final : public EngineSubsystem {
public:
    explicit RenderSceneEngineSubsystem(Allocator& allocator) noexcept;

    void Attach(RenderSceneConnection* connection) noexcept {
        connection_ = connection;
    }

    RenderSceneConnection* Connection() const noexcept {
        return connection_;
    }

private:
    RenderSceneConnection* connection_ = nullptr;
};

ROCKS_WORLDINTEGRATION_API EngineSubsystemType RenderSceneEngineSubsystemType() noexcept;

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::RenderSceneEngineSubsystem, ROCKS_WORLDINTEGRATION_API)
