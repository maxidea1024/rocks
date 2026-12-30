#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// EQS 에셋 노드 기반이다(UE UEnvQueryNode — Docs/Design/AiRuntime 11.6절, AID64). 생성기·시험의
// 설정을 가진 리플렉션 객체이고 EnvQuery 에셋의 하위 객체다. 동작은 template 만들기가 만든 실행
// 노드가 가진다.
//
// 사용 예:
//   auto test = registry.NewObject<EnvQueryTestDistance>(access, TypeIdOf<EnvQueryTestDistance>(),
//                                                        option, "Distance");
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_AI_API EnvQueryNode : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryNode(Allocator& allocator) noexcept {
        (void)allocator;
    }
};

} // namespace rocks
