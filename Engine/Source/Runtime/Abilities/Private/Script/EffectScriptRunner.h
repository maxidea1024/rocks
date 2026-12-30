#pragma once

#include "EffectScriptScope.h"
#include "EffectScriptSetup.h"

#include <Abilities/Script/EffectScript.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/ScriptProxy.h>
#include <Object/TypeLease.h>
#include <World/World.h>

namespace rocks::detail {

// Sparks 규칙 하나의 World 객체다(Docs/Design/Abilities 9.7절). 처음 물을 때 만들고, 스크립트를
// 다시 읽었거나 거듭 멈춰 격리됐으면 새로 만든다. World보다 먼저 없어진다.
class EffectScriptRunner {
public:
    // 물을 함수와, 답이 없을 때 어떻게 되는지다. 로그에 쓴다.
    struct Question {
        StringView function;
        StringView consequence;
    };

    explicit EffectScriptRunner(World& world) noexcept : world_(world) {
    }

    ~EffectScriptRunner() {
        Release();
    }

    EffectScriptRunner(const EffectScriptRunner&) = delete;
    EffectScriptRunner& operator=(const EffectScriptRunner&) = delete;

    // T의 재정의 함수에 묻는다. invoke(T&)는 생성된 호출 함수의 결과를 돌려준다. 오류: 객체를
    // 만들지 못한 까닭, 재정의하지 않았으면 Unsupported, 함수가 돌려준 오류나 멈춘 까닭. 오류면
    // Warning을 한 번 남긴다.
    template <class T, class V, class Invoke>
    Result<V> Ask(const EffectScriptScope& scope, const Question& question,
                  Invoke&& invoke) noexcept {
        Result<V> answer = Result<V>::Failure(ErrorCode::NotReady);
        if (auto ready = Prepare(scope.setup, question.function); !ready) {
            answer = Result<V>::Failure(ready.Error());
        } else {
            const ObjectHandle handle = object_.Handle();
            const auto borrowed = world_.With<T>(handle, [&](T& object) noexcept {
                const ScriptOverrideCheck check = QueryScriptOverride(object, function_);
                if (check != ScriptOverrideCheck::Overridden) {
                    answer = Result<V>::Failure(check == ScriptOverrideCheck::NotOverridden
                                                    ? ErrorCode::Unsupported
                                                    : ErrorCode::NotReady);
                    return;
                }

                // 묻는 가운데 같은 규칙에 또 물을 수 있다.
                EffectScript& shown = object;
                const EffectScriptScope* const outer = shown.scope_;
                shown.scope_ = &scope;
                auto outcome = invoke(object);
                shown.scope_ = outer;
                answer = outcome.called ? Move(outcome.value.Value())
                                        : Result<V>::Failure(outcome.reason);
            });
            if (!borrowed) {
                answer = Result<V>::Failure(borrowed.Error());
            }

            // 답은 이미 냈다. 기다리기 시작한 것은 뜻이 없다.
            world_.CancelPendingScriptCalls(handle);
        }

        if (!answer && !reported_) {
            reported_ = true;
            Report(scope, question, answer.Error(), true);
        }

        return answer;
    }

    // 답이 없는 까닭을 남긴다. isLast면 다음부터는 남기지 않는다고 적는다.
    static void Report(const EffectScriptScope& scope, const Question& question, ErrorCode error,
                       bool isLast) noexcept;

private:
    // 객체를 준비한다. 만들지 못했으면 스크립트를 다시 읽을 때까지 그 까닭을 돌려준다. 바꾸는
    // 동안 도는 수명 hook이 같은 규칙에 물으면 Busy다.
    Result<void> Prepare(const EffectScriptSetup& setup, StringView function) noexcept;
    Result<void> Create(const EffectScriptSetup& setup, const TypeLease& type,
                        StringView function) noexcept;
    void Release() noexcept;

    World& world_;
    RootRef<Object> object_;
    // 재정의할 함수의 ID다.
    Guid function_{};
    // 만들어 본 World::ScriptRevision이다.
    uint32 revision_ = 0;
    ErrorCode error_ = ErrorCode::None;
    bool tried_ = false;
    bool isReplacing_ = false;
    bool reported_ = false;
};

} // namespace rocks::detail
