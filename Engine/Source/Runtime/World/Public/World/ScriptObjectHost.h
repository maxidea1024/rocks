#pragma once

#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <World/ScriptObjectPrepare.h>

namespace rocks {

// World 범위 스크립트(Sparks) 객체를 만들고 끝내는 host다(33.12절 so-D2 — Ai 스크립트 노드처럼
// 스크립트 모듈에 의존하지 않는 엔진 코드가 World를 통해 쓴다). 스크립트 session을 묶은 World의
// ScriptWorld가 채우고(World::SetScriptObjectHost), 쓰는 쪽은 World의 넘기는 함수
// (World::CreateScriptObject 등)를 부른다. World는 host를 소유하지 않는다.
//
// 스레드: World 게임 스레드 전용이다.
class ScriptObjectHost {
public:
    ScriptObjectHost(const ScriptObjectHost&) = delete;
    ScriptObjectHost& operator=(const ScriptObjectHost&) = delete;

    // type(Sparks 클래스)의 객체를 outer 아래 만들고 수명 hook을 부른다: `@cvar` 거울 → `$init` →
    // prepare → Awake → Enable(so-D4). 결과는 생성 루트다(호출자가 강한 참조를 넣을 때까지 쥔다).
    // 오류: Sparks 클래스가 아님 InvalidArgument, Start·Tick 계열 hook이나 `@tick` 인자가 있는
    // 클래스 Unsupported(아무것도 만들지 않는다), 생성 hook fault DependencyFailed, 그 밖은
    // 생성·hook·prepare의 오류(만든 것은 되돌린다 — 원인은 Error 로그).
    virtual Result<RootRef<Object>>
    CreateScriptObject(TypeId type, ObjectHandle outer,
                       const ScriptObjectPrepare& prepare) noexcept = 0;

    // CreateScriptObject로 만든 객체를 끝낸다: Disable → Destroy hook(instance 떼기 — 대기 중
    // 비동기도 취소) 뒤 World에서 파괴한다. 스크립트 호출 안이면 그 호출이 끝날 때까지
    // 미룬다(객체는 그동안 산다 — so-D5). 이 host가 만들지 않은 객체는 Warning 뒤 무시한다.
    virtual void DestroyScriptObject(ObjectHandle object) noexcept = 0;

    // object를 this로 기다리는 스크립트 비동기를 취소한다(so-D9 — UE AbortLatentActions). 지금 도는
    // 스크립트 조각은 취소하지 않는다. 실패는 Warning 로그다.
    virtual void CancelPendingScriptCalls(ObjectHandle object) noexcept = 0;

    // 스크립트를 다시 읽을 때마다 커지는 1부터의 번호다(so-D11). 함수 본문만 바뀌어도 커진다.
    virtual uint32 ScriptRevision() const noexcept = 0;

    // object의 스크립트 함수를 더 부르지 않는지다(so-D12). 짧은 동안 세 번 멈춘 객체는 격리된다.
    // 다시 쓰려면 새로 만든다.
    virtual bool IsScriptObjectIsolated(ObjectHandle object) const noexcept = 0;

    // object에 저장된 값을 되돌렸다(Docs/Design/SaveGame.ko.md SV-D37). 수명 hook보다 먼저 온다.
    // 스크립트 필드의 값을 `@edit` 범위 안으로 고치는 자리다. 스크립트 객체가 아니면 할 일이 없다.
    virtual void OnSavedValuesRestored(ObjectHandle object) noexcept = 0;

    // object를 World 상태에 담아도 되는지다. 게임 밖에서 적재한 모듈의 객체면 거짓이다: 그 모듈이
    // 없는 게임도 저장을 읽을 수 있어야 한다(Docs/Design/SparksRelease.ko.md 7.6절). 스크립트
    // 객체가 아니면 참이다.
    virtual bool MaySaveWithWorld(ObjectHandle object) const noexcept = 0;

    // World가 Actor·Component를 만들거나 깨우는 구간의 시작과 끝이다(Docs/Design/EngineRuntime
    // 17.11절). 스크립트가 부른 엔진 함수가 Sparks 클래스를 만들면 그 생성 hook이 부른 조각 안에서
    // 돌 자리를 연다. 직접 부르지 않고 ScriptCreationScope를 쓴다. BeginCreation의 반환을
    // EndCreation에 그대로 넘긴다. 오류: 생성이 너무 깊이 겹치면 CapacityExceeded(원인 Error 로그).
    virtual Result<uint64> BeginCreation() noexcept = 0;
    virtual void EndCreation(uint64 creation) noexcept = 0;

protected:
    ScriptObjectHost() noexcept = default;
    ~ScriptObjectHost() = default;
};

} // namespace rocks
