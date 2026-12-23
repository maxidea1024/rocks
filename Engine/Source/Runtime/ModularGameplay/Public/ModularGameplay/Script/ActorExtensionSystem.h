#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <ModularGameplay/ExtensionHandlerHandle.h>
#include <ModularGameplay/InitStateWatchHandle.h>
#include <ModularGameplay/Script/InitStateWait.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/ScriptWorldSystem.h>
#include <Tags/Tag.h>
#include <Tags/TagId.h>
#include <World/Actor.h>

namespace rocks {

class ActorExtensionSubsystem;
struct InitStateChange;

// Sparks가 확장 event와 초기화 상태를 쓰는 World 객체다(UE UGameFrameworkComponentManager·
// IGameFrameworkInitStateInterface의 Blueprint 함수 — Docs/Design/ModularGameplay 4.7절). C++는
// ActorExtensionSubsystem을 바로 쓴다.
//
// 기능은 글자 이름으로 고른다. 이미 있거나 없는 것은 보통 일이라 거짓이고 로그가 없다. 잘못된
// 인자와 할당 실패는 거짓에 Warning을 더한다. 확장을 받지 않는 World(편집·미리보기)에서는 처음 한
// 번 Warning을 남기고 아무것도 하지 않는다.
//
// 상태를 옮긴 스크립트 컴포넌트는 OnDestroy에서 RemoveFeatures를 부른다.
//
// 사용 예(Sparks — PawnData가 준비되기를 기다린다. await 뒤에는 이 객체를 다시 얻는다):
//   let ready = Tag("InitState.DataReady");
//   let extensions = World.System<ActorExtensionSystem>();
//   let wait = extensions.WaitForInitState(Owner, "PawnData", ready) ?? return;
//   await wait.Finished;
//   if (!(wait?.HasReached() ?? false)) { return; } // Actor가 사라졌다
//   _ = World.System<ActorExtensionSystem>().ChangeInitState(Owner, "Camera", this, ready);
ROCKS_CLASS(ScriptType)
class ROCKS_MODULARGAMEPLAY_API ActorExtensionSystem final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit ActorExtensionSystem(Allocator& allocator) noexcept;
    ~ActorExtensionSystem() noexcept;

    // --- 수신과 확장 event ---

    // actor가 확장을 받기 시작한다. 이미 받고 있으면 거짓이다.
    ROCKS_FUNCTION(ScriptCallable) bool AddReceiver(WeakObjectRef<Actor> actor) const noexcept;
    // 그만 받는다. 붙은 컴포넌트가 떨어지고 초기화 상태도 지워진다. 받지 않고 있으면 거짓이다.
    ROCKS_FUNCTION(ScriptCallable) bool RemoveReceiver(WeakObjectRef<Actor> actor) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsReceiver(WeakObjectRef<Actor> actor) const noexcept;
    // actor의 확장 처리기에 tag를 보낸다. 받지 않는 Actor면 거짓이다.
    ROCKS_FUNCTION(ScriptCallable)
    bool SendEvent(WeakObjectRef<Actor> actor, const tags::Tag& tag) const noexcept;

    // --- 상태 순서 ---

    // 순서에 state를 넣는다. after가 비면 맨 뒤, 아니면 그 바로 뒤다. 이미 있거나 after가 순서에
    // 없으면 거짓이다. 순서는 맵을 바꿔도 남는다.
    ROCKS_FUNCTION(ScriptCallable)
    bool RegisterInitState(const tags::Tag& state, const tags::Tag& after) const noexcept;
    // 순서에서 state가 relative와 같거나 뒤인지다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsAtOrAfter(const tags::Tag& state, const tags::Tag& relative) const noexcept;

    // --- 기능 ---

    // actor의 feature를 implementer가 구현한다고 적는다. 상태는 바꾸지 않는다.
    ROCKS_FUNCTION(ScriptCallable)
    bool RegisterFeature(WeakObjectRef<Actor> actor, StringView feature,
                         WeakObjectRef<Object> implementer) const noexcept;
    // feature를 state로 옮기고 알린다. 없던 기능이면 만든다.
    ROCKS_FUNCTION(ScriptCallable)
    bool ChangeInitState(WeakObjectRef<Actor> actor, StringView feature,
                         WeakObjectRef<Object> implementer, const tags::Tag& state) const noexcept;
    // implementer가 구현한 기능을 모두 지운다.
    ROCKS_FUNCTION(ScriptCallable)
    bool RemoveFeatures(WeakObjectRef<Actor> actor,
                        WeakObjectRef<Object> implementer) const noexcept;
    // 지금 상태다. 없는 기능이거나 등록만 했으면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    tags::Tag InitState(WeakObjectRef<Actor> actor, StringView feature) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool HasReached(WeakObjectRef<Actor> actor, StringView feature,
                    const tags::Tag& state) const noexcept;
    // excluding을 뺀 모든 기능이 이르렀는지다. excluding이 비면 모두 본다. 기능이 없으면 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool HaveAllReached(WeakObjectRef<Actor> actor, const tags::Tag& state,
                        StringView excluding) const noexcept;
    // 구현 객체다. 없거나 사라졌으면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    WeakObjectRef<Object> Implementer(WeakObjectRef<Actor> actor,
                                      StringView feature) const noexcept;

    // actor의 feature가 state나 그 뒤에 이르기를 기다린다. 이미 이르렀으면 다음 프레임에 끝난다.
    // feature가 비면 아무 기능, state가 비면 아무 상태다. Actor가 없으면 null이다.
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<InitStateWait> WaitForInitState(WeakObjectRef<Actor> actor, StringView feature,
                                                  const tags::Tag& state) const noexcept;

    // --- event ---
    //
    // 둘 다 World 전체의 것이라, 듣는 스크립트마다 모든 변화에 한 번씩 돈다. World에 하나뿐인
    // 스크립트가 쓴다. 한 Actor의 기능을 기다릴 때는 WaitForInitState를 쓴다.

    // 이 World의 어느 Actor의 기능이든 상태가 바뀌었다(UE FActorInitStateChangedBPDelegate). 이
    // 객체를 처음 얻은 뒤의 변화만 온다. 지나간 것은 HasReached로 묻는다.
    ROCKS_PROPERTY(ScriptAssignable, Params = "actor,feature,implementer,state")
    Event<WeakObjectRef<Actor>, const String&, WeakObjectRef<Object>, const tags::Tag&>
        initStateChanged;
    // 어느 수신 Actor에든 확장 event가 갔다. 수신 시작과 끝도 온다.
    ROCKS_PROPERTY(ScriptAssignable, Params = "actor,tag")
    Event<WeakObjectRef<Actor>, const tags::Tag&> extensionEventSent;

protected:
    Result<void> OnBound() noexcept override;
    void OnReleased() noexcept override;
    void OnFrame() const noexcept override;

private:
    // 이 World의 관리자다. 없으면 처음 한 번 Warning을 남기고 null이다.
    ActorExtensionSubsystem* Extensions() const noexcept;
    // function이 error로 실패했다. 보통 일이면 로그가 없다. 늘 거짓이다.
    bool Fail(StringView function, ErrorCode error) const noexcept;
    bool Check(StringView function, const Result<void>& result) const noexcept {
        return result.IsOk() || Fail(function, result.Error());
    }

    // 스크립트 태그의 번호다. 빈 태그면 0이고, 사전에 없으면 실패를 알리고 빈 값이다.
    Optional<tags::TagId> ReadTag(StringView function, const tags::Tag& tag) const noexcept;
    // 이미 있는 이름이다. 없으면 아무 기능도 아닌 이름이므로 빈 값이다.
    Optional<Name> FindName(StringView text) const noexcept;
    // 없으면 만든다. 실패를 알리고 빈 값이다.
    Optional<Name> MakeName(StringView function, StringView text) const noexcept;

    void Forward(const InitStateChange& change) noexcept;
    void Forward(World& world, ObjectHandle actor, tags::TagId event) noexcept;

    ROCKS_NATIVE() Allocator* allocator_;
    ROCKS_NATIVE() InitStateWatchHandle watch_;
    ROCKS_NATIVE() ExtensionHandlerHandle handler_;
    // 끝나지 않은 기다리기와, 끝을 알린 뒤 다음 프레임까지 붙잡는 것이다. 함수가 모두 const라
    // mutable이다.
    ROCKS_NATIVE() mutable Array<SharedPtr<detail::InitStateWaitRecord>> waits_;
    ROCKS_NATIVE() mutable Array<SharedPtr<detail::InitStateWaitRecord>> ended_;
    // 처리기를 달고 떼는 동안 오는 등록 알림은 넘기지 않는다.
    ROCKS_NATIVE() bool forwarding_ = false;
    ROCKS_NATIVE() mutable bool warnedMissing_ = false;
};

} // namespace rocks
