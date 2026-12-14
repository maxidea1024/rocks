#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// data provider 설정의 기반이다(UE UAIDataProvider — Docs/Design/AiRuntime 11.3절, AID67). 값
// struct(AiDataProviderFloatValue 등)의 binding이 InstancedStruct<AiDataProvider>로 쥐고, 담긴
// 설정 struct 형식이 프로세스 전역 binder 표(AiDataProviderRegistry.h)에서 값을 만드는 함수를
// 고른다. 기반 자체는 binder가 없다.
//
// 사용 예(게임 provider):
//   ROCKS_STRUCT()
//   struct MyHealthProvider : public AiDataProvider { ROCKS_GENERATED_BODY() };
//   (void)RegisterAiDataProvider(TypeIdOf<MyHealthProvider>(), &BindMyHealth);
ROCKS_STRUCT()
struct ROCKS_AI_API AiDataProvider {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks
