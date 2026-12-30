#pragma once

#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Event.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/ScriptAudioSystem.h>
#include <ScriptWorld/ScriptPhysicsSystem.h>
#include <ScriptWorld/ScriptRenderingSystem.h>
#include <ScriptWorld/ScriptWorldSystem.h>
#include <ScriptWorld/WorldService.h>

namespace rocks {

class ScriptWorldSubsystem;

// Sparks 문맥 이름 `World`가 가리키는 객체다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.1절
// f1-D3·D4). ScriptWorldSubsystem이 묶은 World마다 하나 만들어 runtime 문맥으로 두고, World
// 이벤트를 발행한다(Sparks `on World.GameStarted()` — World 이벤트 proxy). 게임 코드는 만들지
// 않는다(subsystem `Context()`로 찾는다).
//
// 사용 예(Sparks):
//   class Greeter : Actor {
//       on World.GameStarted() { ... }   // BeginPlay 뒤 첫 스크립트 단계에 한 번
//   }
//
// WorldOnly가 아니다: Actor·Level 장부 밖 transient 객체로 World registry에 직접 만들고(생성 허가
// 키 없음), subsystem이 RootRef로 수명을 쥔다. 저장·복제되지 않는다. 그 World의 WorldService
// instance는 `services`가 쥔다(19.3절 f2-D3).
//
// 스레드: World의 게임 스레드에서만 접근한다.
ROCKS_CLASS(ScriptType, Name = "World")
class ROCKS_SCRIPTWORLD_API ScriptWorldContext : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptWorldContext(Allocator& allocator) noexcept
        : gameStarted(allocator), services(allocator), serviceTypes(allocator) {
    }

    // World BeginPlay(Actor OnStart 앞)에 한 번 발행한다. 실행 밖 발행이라 Sparks handler는 다음
    // 스크립트 단계(ScriptInput)에 받는다.
    ROCKS_PROPERTY(ScriptAssignable) Event<> gameStarted;

    // 이 World의 WorldService instance다(만든 순 — runtime 모듈 순 → 모듈 안 클래스 순,
    // ScriptWorldSubsystem이 만들고 끝낼 때 비운다, 19.5절 f2b-D3·D7). 게임 코드는 바꾸지 않는다.
    ROCKS_PROPERTY(Transient, ReadOnly) ObjectRefArray<WorldService> services;
    // `World.Audio` 객체다(Docs/Design/ScriptRuntime/26-EI5f.ko.md 30.1절 f-D1).
    // ScriptWorldSubsystem이 문맥을 만들 때 함께 만들어 넣는다(강한 참조가 수명을 쥔다). 게임
    // 코드는 바꾸지 않는다.
    ROCKS_PROPERTY(Transient, ReadOnly) ObjectRef<ScriptAudioSystem> audio;

    // Sparks `World.Audio`다(30.3절 f-D10 — null 아님 계산 속성, SparksBinding B32 개정 14). 함수는
    // 오디오 bridge(ScriptAudio)가 준다.
    //
    // 사용 예(Sparks):
    //   World.Audio.PlayAt(Asset("/Game/Audio/Boom"), Owner.Location);
    ROCKS_FUNCTION(Pure, ScriptGetter = "Audio", ScriptNonNull)
    WeakObjectRef<ScriptAudioSystem> Audio() const noexcept {
        return WeakObjectRef<ScriptAudioSystem>(audio.Handle());
    }

    // `World.Rendering` 객체다(Docs/Design/RenderTargetTexture 13장). 수명·만들기는 audio와 같다.
    // 게임 코드는 바꾸지 않는다.
    ROCKS_PROPERTY(Transient, ReadOnly) ObjectRef<ScriptRenderingSystem> rendering;

    // Sparks `World.Rendering`이다(null 아님 계산 속성). 함수는 렌더링 bridge(ScriptRendering)가
    // 준다.
    //
    // 사용 예(Sparks):
    //   Target = World.Rendering.CreateRenderTarget(256, 256, RenderTargetTextureFormat.RGBA8);
    ROCKS_FUNCTION(Pure, ScriptGetter = "Rendering", ScriptNonNull)
    WeakObjectRef<ScriptRenderingSystem> Rendering() const noexcept {
        return WeakObjectRef<ScriptRenderingSystem>(rendering.Handle());
    }

    // `World.Physics` 객체다(Docs/Design/ScriptRuntime/27-EI5i.ko.md 31.1절 i-D1). 수명·만들기는
    // audio와 같다. 게임 코드는 바꾸지 않는다.
    ROCKS_PROPERTY(Transient, ReadOnly) ObjectRef<ScriptPhysicsSystem> physics;

    // Sparks `World.Physics`다(null 아님 계산 속성 — i-D1). 장면 질의 함수를 준다.
    //
    // 사용 예(Sparks):
    //   let hit = World.Physics.Raycast(from, to, CollisionChannel.Visibility);
    ROCKS_FUNCTION(Pure, ScriptGetter = "Physics", ScriptNonNull)
    WeakObjectRef<ScriptPhysicsSystem> Physics() const noexcept {
        return WeakObjectRef<ScriptPhysicsSystem>(physics.Handle());
    }

    // 이 World의 WorldService instance 중 클래스가 정확히 type인 것이다(19.7절 f2c-D5 — 기반
    // 클래스로 찾지 않는다). 없으면 null이다. 만드는 동안(Awake·Enable)에는 앞서 만든 service만
    // 보인다.
    //
    // 사용 예(Sparks — 스크립트는 null 아님으로 받는다, ScriptNonNull):
    //   class Score : WorldService {
    //       var Total: int = 0;
    //       fn Add(amount: int) { Total += amount; }
    //   }
    //   class Coin : Actor {
    //       fn Collect() { World.Service<Score>().Add(1); }
    //   }
    // 찾지 못하면 host가 호출을 계약 위반으로 멈춘다(원인 Error 로그).
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptNonNull)
    WeakObjectRef<WorldService> Service(ClassRef<WorldService> type) const noexcept;

    // C++ 모듈이 여는 World 객체다(19.16절). 정확히 type인 객체 하나를 처음 부를 때 만들고 World가
    // 끝날 때까지 다시 쓴다. 추상 클래스이거나 만들지 못하면 null이다(원인은 Error 로그).
    //
    // 사용 예(Sparks — 스크립트는 null 아님으로 받는다, ScriptNonNull):
    //   let objects = World.System<SmartObjectSystem>();
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptNonNull)
    WeakObjectRef<ScriptWorldSystem> System(ClassRef<ScriptWorldSystem> type) const noexcept;

    // System이 객체를 얻는 곳이다. ScriptWorldSubsystem이 채우고 World를 놓을 때 비운다. 게임
    // 코드는 바꾸지 않는다.
    ROCKS_NATIVE() ScriptWorldSubsystem* host = nullptr;

    // services와 같은 순서의 instance 클래스 TypeId다(리플렉션 밖 — 문맥 객체는 Registry를 모르므로
    // ScriptWorldSubsystem이 services와 함께 채우고 비운다). 게임 코드는 바꾸지 않는다.
    ROCKS_NATIVE() Array<TypeId> serviceTypes;
};

} // namespace rocks
