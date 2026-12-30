#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// EQS context 형식의 표지 기반이다(UE UEnvQueryContext — Docs/Design/AiRuntime 11.5절, AID66). 노드
// 필드는 이 struct를 이은 표지 struct의 TypeId(Guid)로 context를 가리킨다(UE TSubclassOf). 값을
// 내는 일은 그 형식으로 등록한 실행 context(EnvQueryRuntimeContext)가 한다. 표지는 값을 갖지
// 않는다 — context 설정 값은 실행 객체가 갖는다(UE의 클래스 기본값 자리).
//
// 사용 예(게임 context):
//   ROCKS_STRUCT()
//   struct MyPlayerContext : public EnvQueryContext { ROCKS_GENERATED_BODY() };
//   (void)RegisterEnvQueryContext(TypeIdOf<MyPlayerContext>(), &MakeMyPlayerContext);
//   distanceTest.distanceTo = TypeIdOf<MyPlayerContext>();
ROCKS_STRUCT()
struct ROCKS_AI_API EnvQueryContext {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks
