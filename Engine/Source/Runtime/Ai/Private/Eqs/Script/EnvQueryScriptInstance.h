#pragma once

#include <Ai/Eqs/Script/EnvQueryScriptObject.generated.h>
#include <Ai/Eqs/Script/EnvQueryScriptObject.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBag.h>
#include <World/World.h>

namespace rocks {

// EnvQueryManager가 가진 EQS 스크립트 객체 하나다(Docs/Design/AiRuntime 14.15절): World에 만들어
// 루트로 쥐고, 없어질 때 끝낸다. 부르는 문맥을 채우고 되돌리는 일도 한다.
//
// 스레드: World 게임 스레드 전용이다. World보다 먼저 없앤다.
class EnvQueryScriptInstance {
public:
    // scriptClass(base 파생 Sparks 클래스)의 객체를 만들고 values(null 가능)를 필드에 쓴다. label은
    // 로그에 쓰는 이름이다(사본을 쥔다). 오류: 등록되지 않은 클래스·파생 아님(타입 표의 오류),
    // World::CreateScriptObject 오류, 할당 실패.
    static Result<UniquePtr<EnvQueryScriptInstance>> Make(World& world, Allocator& allocator,
                                                          TypeId scriptClass, TypeId base,
                                                          const PropertyBag* values,
                                                          StringView label) noexcept;

    EnvQueryScriptInstance(World& world, RootRef<Object> root, String label) noexcept;

    EnvQueryScriptInstance(const EnvQueryScriptInstance&) = delete;
    EnvQueryScriptInstance& operator=(const EnvQueryScriptInstance&) = delete;

    // 객체의 호출 상태를 비우고 World::DestroyScriptObject로 끝낸다.
    ~EnvQueryScriptInstance();

    StringView Label() const noexcept {
        return label_.View();
    }

    // 객체를 빌려 call을 채우고 function(script)을 부른 뒤 앞의 call로 되돌린다(겹친 호출에도
    // 맞다). 빌리지 못하면 Error 로그다. 부르는 동안 이 instance가 없어져도 된다.
    template <class Script, class Function>
    void Call(const EnvQueryScriptCall& call, Function&& function) const noexcept {
        auto done = world_.With<Script>(root_.Handle(), [&](Script& script) noexcept {
            const EnvQueryScriptCall outer = script.CallState().call;
            script.CallState().call = call;
            function(script);
            script.CallState().call = outer;
        });
        if (!done) {
            ReportLost(done.Error());
        }
    }

private:
    void ReportLost(ErrorCode error) const noexcept;

    World& world_;
    RootRef<Object> root_;
    String label_;
};

// script가 functionId를 재정의했는지다. 판정할 수 없으면(NotReady) 객체마다 한 번 Warning 뒤
// 거짓이다(14.5절과 같다).
bool EnvQueryScriptOverrides(EnvQueryScriptObject& script, const Guid& functionId,
                             StringView function) noexcept;

// 스크립트 구현을 부르지 못했다 — 객체마다 한 번 Warning이다(구현 없음으로 본다 — AID98).
void WarnEnvQueryScriptCallFailed(EnvQueryScriptObject& script, StringView function,
                                  ErrorCode reason) noexcept;

} // namespace rocks
