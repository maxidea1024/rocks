#pragma once

#include <Ai/DataProviders/AiDataProviderValues.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AiSystem;
class World;

// provider를 묶는 문맥이다(UE BindData(Owner, RequestId) — Docs/Design/AiRuntime 11.3절). world는
// 값을 읽는 World(없으면 정적 값만 읽는다), owner는 값의 주인(EQS 질의 주인·behavior tree Pawn),
// queryId는 EQS 질의 id(질의 밖이면 -1 — EnvQueryInvalidId)다. 부르는 동안만 산다.
//
// 사용 예:
//   const AiDataProviderBindContext bind{&world, queryOwner, queryId};
//   const float radius = gridSize.Value(bind);
struct AiDataProviderBindContext {
    World* world = nullptr;
    ObjectHandle owner;
    int32 queryId = -1;
};

// provider 설정 형식 하나의 값 함수다(RegisterAiDataProvider로 넣는다). system은 World의
// AiSystem(난수), config는 그 설정 struct 값이고, 실패는 원인 오류다(읽는 쪽이 Error 로그 뒤
// 기본값을 쓴다).
using AiDataProviderBindFunction = Result<AiDataProviderValues> (*)(
    AiSystem& system, const AiDataProviderBindContext& context, const void* config) noexcept;

} // namespace rocks
