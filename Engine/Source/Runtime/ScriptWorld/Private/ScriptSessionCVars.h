#pragma once

#include <Config/CVarDefinition.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <SparksVm/VmHost.h>

// script session의 내장 CVar 지원이다(Docs/Design/ScriptRuntime/21-EI5d.ko.md 25절 d-D3·25.6절
// d3-D4·D5): 리터럴 공급자 `CVarRef`(`CVar("x")`), host 언어 함수 `CVarRef.Value`·`CVars.Find`,
// 언어 이벤트 `CVars.Changed`, host 값 종류 CVar를 runtime에 넣는다. 설정 문맥·범위는 session의
// SettingsWorld가 정한다. session이 소유하고 session보다 먼저 없어진다. 공개 API가 아니다.
namespace rocks {

class ScriptRuntime;
class ScriptSession;
class World;

namespace detail {

class ScriptCVarSupport {
public:
    ScriptCVarSupport(ScriptSession& session, Allocator& allocator) noexcept;
    ScriptCVarSupport(const ScriptCVarSupport&) = delete;
    ScriptCVarSupport& operator=(const ScriptCVarSupport&) = delete;
    ~ScriptCVarSupport();

    // BindWorld가 새 runtime에 모듈 등록 전에 부른다. 등록 실패는 그 오류다(원인은 runtime 로그).
    Result<void> Install(ScriptRuntime& runtime) noexcept;

    // world 설정 문맥의 Sync를 관찰한다(d3-D4 — 기준 snapshot은 지금 것). 설정 문맥이 없는 World는
    // 관찰할 것이 없다(성공). 실패는 할당 실패뿐이다. 앞 관찰은 먼저 푼다.
    Result<void> Watch(World& world) noexcept;
    // 관찰을 푼다(관찰하지 않으면 아무 일도 없다).
    void Unwatch() noexcept;

    ScriptSession& Session() const noexcept {
        return *session_;
    }

    // 살아 있는 `CVars.Changed` 묶음 수다(구독 instance마다 하나 — 시험·진단).
    usize ChangedBindingCount() const noexcept {
        return bindings_.Size();
    }

private:
    // 구독 instance 하나의 묶음이다(같은 instance의 handler 수를 센다).
    struct Binding {
        uint64 subscriber = 0;
        uint32 count = 0;
        sparks::VmEventKey key;
    };

    static Result<void> Connect(void* context, uint64 value, uint64 publisher, uint64 subscriber,
                                const sparks::VmEventKey& key) noexcept;
    static void Disconnect(void* context, uint64 value, uint64 publisher,
                           uint64 subscriber) noexcept;
    usize FindBinding(uint64 subscriber) const noexcept;
    void OnSynced(const config::SyncChanges& changes) noexcept;

    ScriptSession* session_;
    Array<Binding> bindings_;
    // 관찰하는 설정 문맥·World 범위·기준 snapshot이다(관찰하지 않으면 null).
    config::ConfigContext* watched_ = nullptr;
    cvar::CVarScopeId scope_{};
    DelegateHandle synced_;
    SharedPtr<const config::ConfigSnapshot> baseline_;
};

} // namespace detail

} // namespace rocks
