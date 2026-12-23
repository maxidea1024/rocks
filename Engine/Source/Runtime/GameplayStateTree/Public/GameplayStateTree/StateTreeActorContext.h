#pragma once

#include <Core/Containers/InlineArray.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>
#include <StateTree/Execution/StateTreeDataView.h>
#include <StateTree/Execution/StateTreeExternalDataCollector.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class StateTreeExecutionContext;
class StateTreeWorldAccess;

// Actor에서 도는 tree의 실행 문맥을 채운다(UE UStateTreeComponentSchema::SetContextRequirements·
// CollectExternalData — Docs/Design/StateTree 12.4절). StateTreeComponentSchema나 그 파생으로
// 컴파일한 tree에 쓴다.
//
// 사용 예:
//   StateTreeActorContext actor(access, AiOwner());   // context보다 먼저 만든다
//   StateTreeExecutionContext context(data, GetWorld().Tags());
//   if (actor.Apply(context, true)) { context.Tick(deltaTime); }
//
// 수명: context보다 오래 살아야 한다. access는 context에서 만든 약한 문맥보다도 오래 살아야 한다.
class ROCKS_GAMEPLAYSTATETREE_API StateTreeActorContext final
    : public StateTreeExternalDataCollector {
public:
    // aiController는 이 판단의 AI Controller다(BrainComponent::AiOwner — 없으면 빈 handle).
    StateTreeActorContext(const StateTreeWorldAccess& access, ObjectHandle aiController) noexcept
        : access_(access), aiController_(aiController) {
    }

    StateTreeActorContext(const StateTreeActorContext&) = delete;
    StateTreeActorContext& operator=(const StateTreeActorContext&) = delete;

    // 객체 접근, 외부 data 수집기, 문맥 data `Actor`·`AiController`를 준다. 필수 문맥 data가 모두
    // 맞으면 참이다. logErrors면 못 찾은 까닭을 Error로 남긴다. 다른 문맥 data가 있는 스키마는 이
    // 뒤에 넣고 StateTreeExecutionContext::AreContextDataViewsValid를 다시 본다.
    // StateTreeWorldAccess::BeginExit 안이고 조종하던 Pawn을 놓았으면 그 Actor를 대신 준다.
    bool Apply(StateTreeExecutionContext& context, bool logErrors) noexcept;

    // 이름의 문맥 data에 객체를 넣는다. 다른 문맥 data가 있는 스키마가 Apply 뒤에 쓴다. 빈
    // handle이나 없어진 객체면 그 문맥 data를 지운다. 없는 이름이면 거짓이다.
    //
    // 사용 예:
    //   static_cast<void>(actor.Apply(context, false));
    //   static_cast<void>(actor.SetObject(context, "SmartObjectActor", bench));
    //   if (context.AreContextDataViewsValid()) { context.Tick(deltaTime); }
    bool SetObject(StateTreeExecutionContext& context, StringView name,
                   ObjectHandle object) noexcept;

    // 이 판단이 움직이는 Actor다: AI Controller의 Pawn, AI Controller가 없으면 주인.
    ObjectHandle ControlledActor() const noexcept;

    bool CollectExternalData(const StateTreeExecutionContext& context,
                             const StateTreeTemplate& tree, Span<const StateTreeDataDesc> descs,
                             Span<StateTreeDataView> out) noexcept override;

private:
    // 문맥 data `Actor`에 넣을 객체다: classType인 AI Controller, 아니면 그 Pawn, AI Controller가
    // 없으면 주인 Actor.
    ObjectHandle FindContextActor(TypeId classType) const noexcept;
    // 외부 data 서술에 맞는 객체다(없으면 빈 handle).
    ObjectHandle FindExternalObject(TypeId type) const noexcept;
    // controller가 조종하는 Pawn이다. 멈추는 중에는 놓은 Pawn이다.
    ObjectHandle PawnOf(ObjectHandle controller) const noexcept;
    // object의 view다. 빈 handle이나 볼 수 없는 객체는 빈 view다.
    StateTreeDataView ViewOf(ObjectHandle object) noexcept;

    const StateTreeWorldAccess& access_;
    ObjectHandle aiController_;
    // view가 가리키는 클래스 lease다(겹치지 않는다).
    InlineArray<TypeLease, StateTreeMaxContextDataViews> leases_;
};

} // namespace rocks
