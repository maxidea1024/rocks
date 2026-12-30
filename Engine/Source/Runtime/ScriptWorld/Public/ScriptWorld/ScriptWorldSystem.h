#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

class ScriptWorldSubsystem;
class World;

// C++ 모듈이 Sparks에 여는 World 객체의 기반이다(UE Blueprint가 얻는 World subsystem —
// Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.16절). Sparks는 `World.System<T>()`로 얻는다.
// World마다 클래스 하나에 객체 하나이고, 처음 얻을 때 만든다. 게임 코드는 만들지 않는다.
//
// 사용 예(C++):
//   ROCKS_CLASS(ScriptType)
//   class WeatherSystem final : public ScriptWorldSystem {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit WeatherSystem(Allocator& allocator) noexcept : ScriptWorldSystem(allocator) {}
//       ROCKS_FUNCTION(ScriptCallable, Pure) double Rain() const noexcept;
//   };
//
// 사용 예(Sparks):
//   if (World.System<WeatherSystem>().Rain() > 0.5) { ... }
//
// 스크립트가 부르는 함수는 const로 둔다. 함수가 부른 엔진 코드가 Sparks 재정의를 거쳐 같은 객체를
// 다시 부를 수 있다. 바꾸는 상태는 mutable이거나 객체 밖에 둔다.
//
// 스레드: World의 게임 스레드에서만 접근한다. 저장·복제되지 않는다.
ROCKS_CLASS(ScriptType, Abstract)
class ROCKS_SCRIPTWORLD_API ScriptWorldSystem : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptWorldSystem(Allocator& allocator) noexcept;

    // 묶인 World다. World가 끝나면 nullptr이다. 스크립트가 객체를 그 뒤에도 쥐고 있을 수 있다.
    World* BoundWorld() const noexcept {
        return world_;
    }

protected:
    // World에 묶였다. 아직 스크립트에 주기 전이다. 실패하면 OnReleased를 부르고 버린다 — 스크립트는
    // 객체를 받지 못하고(Error 로그), 다음에 얻을 때 새로 만든다.
    virtual Result<void> OnBound() noexcept;
    // World가 끝난다. BoundWorld는 이 함수가 끝날 때까지 유효하다.
    virtual void OnReleased() noexcept;
    // 프레임마다 ScriptResume 단계의 재개 앞에서 한 번이다. 일시 정지 중에도 부른다. 여기서 발행한
    // event는 그 단계에 스크립트로 간다. 편집 World에서는 부르지 않는다.
    virtual void OnFrame() const noexcept;

private:
    friend class ScriptWorldSubsystem;

    ROCKS_NATIVE() World* world_ = nullptr;
};

} // namespace rocks
