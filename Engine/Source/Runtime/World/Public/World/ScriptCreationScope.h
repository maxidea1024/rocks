#pragma once

#include <Base/Types.h>
#include <Core/Error.h>

namespace rocks {

class ScriptObjectHost;
class World;

// World의 객체를 만들고 깨우는 구간이다(Docs/Design/EngineRuntime/17-ActorLifecycle.ko.md 17.11절).
// Sparks 클래스는 만들 때 생성 hook(Awake·Enable)을 돌린다. 스크립트가 부른 엔진 함수가 그런 객체를
// 만들면 스크립트가 이미 돌고 있으므로, 이 구간 안에서만 그 hook이 부른 조각 안에 끼어 돈다.
//
// World::SpawnActor·FinishSpawning·AddComponent 계열과 prefab spawn이 스스로 연다. 그것들을 부르는
// 코드는 이 타입이 필요 없다. 객체를 직접 만들어 World::AdoptActors로 넣는 엔진 코드는 만들기 전에
// 연다. 스크립트가 돌고 있지 않거나 스크립트 session이 없으면 아무 일도 하지 않는다.
//
// 사용 예:
//   const ScriptCreationScope creation(world);
//   if (creation.Refusal() != ErrorCode::None) {
//       return Result<void>::Failure(creation.Refusal());   // 아무것도 만들지 않는다
//   }
//   ... 객체 만들기, World::AdoptActors ...
//
// 스레드: World 게임 스레드 전용이다. 연 순서의 거꾸로 닫혀야 하므로 지역 변수로만 쓴다.
class ROCKS_WORLD_API ScriptCreationScope {
public:
    explicit ScriptCreationScope(World& world) noexcept;
    ~ScriptCreationScope();

    ScriptCreationScope(const ScriptCreationScope&) = delete;
    ScriptCreationScope& operator=(const ScriptCreationScope&) = delete;

    // 구간을 열지 못한 이유다. None이면 만들어도 된다. CapacityExceeded면 생성이 너무 깊이 겹쳤다
    // (생성 hook이 다시 만드는 사슬 — 원인은 Error 로그).
    ErrorCode Refusal() const noexcept {
        return refusal_;
    }

private:
    // 구간을 연 host다. 닫을 것이 없으면 nullptr이다.
    ScriptObjectHost* host_ = nullptr;
    uint64 creation_ = 0;
    ErrorCode refusal_ = ErrorCode::None;
};

} // namespace rocks
