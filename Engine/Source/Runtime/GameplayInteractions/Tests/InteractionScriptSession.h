#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <ScriptWorld/ScriptSession.h>

namespace rocks::interaction_test {

// 시험 게임의 Sparks session을 가진 Engine 하위 시스템이다. World는 바깥 계층 창으로 이 session을
// 찾는다. 모듈은 World를 시작한 뒤에 더한다.
class InteractionScriptSession final : public EngineSubsystem {
public:
    InteractionScriptSession() noexcept : session_(allocator_) {
    }

    Result<void> Initialize(Engine& engine) noexcept override;
    Span<const SubsystemKey> OuterObjectKeys() const noexcept override;
    void* FindOuterObject(SubsystemKey key) noexcept override;
    void OnWorldDestroyed(Engine& engine, World& world) noexcept override;

    ScriptSession& Session() noexcept {
        return session_;
    }

private:
    SystemAllocator allocator_;
    ScriptSession session_;
};

} // namespace rocks::interaction_test
