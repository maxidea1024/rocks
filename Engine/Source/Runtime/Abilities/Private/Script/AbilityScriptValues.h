#pragma once

#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityEventData.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/Script/AbilityEffectSpecObject.h>
#include <Abilities/Script/AbilityScriptEvent.h>
#include <Abilities/Script/AbilityTargets.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/TraceHit.h>
#include <Tags/Tag.h>
#include <Tags/TagId.h>
#include <Tags/TagIdSet.h>
#include <World/Physics/HitResult.h>

namespace rocks {

class World;

namespace detail {

struct AbilityInstance;
struct AbilityObjectRecord;

// 엔진의 값과 Sparks에 주는 객체 사이를 옮긴다(Docs/Design/Abilities 9.2절).
struct AbilityScriptValues {
    // 읽는 동안 붙잡은 대상 목록이다.
    struct Targets {
        const AbilityTargetData* data = nullptr;
        SharedPtr<AbilityObjectRecord> held{};
    };

    // 값을 가진 객체를 만든다. maker가 도는 능력이면 그 시작이 끝날 때까지, 아니면 다음 프레임의
    // 스크립트 단계까지 붙잡는다. maker는 비어도 된다. 오류: 붙잡을 곳이 없는 World면 NotReady,
    // 할당 실패.
    static Result<WeakObjectRef<AbilityTargets>>
    Make(World& world, AbilityTargetData&& data, const SharedPtr<AbilityInstance>& maker) noexcept;
    static Result<WeakObjectRef<AbilityEffectSpecObject>>
    Make(World& world, AbilityEffectSpec&& spec, const SharedPtr<AbilityInstance>& maker) noexcept;

    // record를 owner가 World에 있는 동안 더 붙잡는다. owner가 비면 다음 프레임까지다. 오류는
    // AbilityWorldSystem::Keep의 것이다.
    static Result<void> Keep(const SharedPtr<AbilityObjectRecord>& record,
                             ObjectHandle owner) noexcept;

    // 값을 빌려 줄 빈 객체다. 오류: 할당 실패.
    static Result<RootRef<AbilityEffectSpecObject>>
    MakeLender(World& world, const SharedPtr<AbilityInstance>& maker) noexcept;
    // object가 spec을 빌린다. null이면 비운다. 반환: 앞서 빌린 것이다.
    static AbilityEffectSpec* Lend(AbilityEffectSpecObject& object,
                                   AbilityEffectSpec* spec) noexcept;

    // targets의 목록이다. null이거나 이미 놓은 것이면 data가 null이다.
    static Targets Read(World& world, const WeakObjectRef<AbilityTargets>& targets) noexcept;

    // --- 태그 ---

    // 오류: 태그 사전이 없는 World면 Unsupported, 비었거나 사전에 없는 태그면 InvalidArgument.
    static Result<tags::TagId> ToTag(const World& world, const tags::Tag& tag) noexcept;
    // 오류: 태그 사전이 없는 World면 Unsupported, 사전에 없는 태그가 있으면 InvalidArgument, 할당
    // 실패.
    static Result<tags::TagIdSet> ToTags(World& world, const tags::TagSet& tags) noexcept;

    // --- struct ---

    // 이벤트의 대상 목록은 새 객체가 된다. maker는 Make와 같다. 오류: 할당 실패.
    static Result<void> FromEvent(World& world, const AbilityEventData& event,
                                  const SharedPtr<AbilityInstance>& maker,
                                  AbilityScriptEvent& out) noexcept;
    // 오류: 사전에 없는 태그나 이미 놓은 대상 목록이면 InvalidArgument, 태그 사전이 없으면
    // Unsupported, 할당 실패.
    static Result<AbilityEventData> ToEvent(World& world, const AbilityScriptEvent& event) noexcept;

    static TraceHit FromHit(const HitResult& hit) noexcept;
    static HitResult ToHit(const TraceHit& hit) noexcept;

    // 스크립트에 줄 객체다. 스크립트는 World의 객체만 받을 수 있으므로 에셋처럼 다른 Registry의
    // 것이면 null이다. 그대로 주면 그 값이 든 부름 전체가 거절된다.
    static WeakObjectRef<Object> ToObject(World& world, ObjectHandle object) noexcept;

    // handle이 World에 남아 있을 객체인지다.
    static bool IsHere(World& world, ObjectHandle object) noexcept;

private:
    template <class T>
    static Result<RootRef<AbilityScriptObject>>
    MakeObject(World& world, const SharedPtr<AbilityInstance>& maker) noexcept;
    // 객체를 붙잡고 fill로 값을 넣는다.
    template <class T, class Fill>
    static Result<WeakObjectRef<T>> MakeHeld(World& world, const SharedPtr<AbilityInstance>& maker,
                                             Fill&& fill) noexcept;
};

} // namespace detail
} // namespace rocks
