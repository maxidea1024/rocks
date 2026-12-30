#pragma once

#include <Ai/Eqs/AiDynamicParam.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 질의 에셋이 요구하는 매개변수에 params를 맞춘다(UE UEnvQuery::CollectQueryParams —
// Docs/Design/AiRuntime 13.5절). 편집기가 노드의 질의를 바꿀 때 부른다(에셋 범위).
//
// - query가 null이면 params를 비운다.
// - option마다 생성기·시험(null 시험은 건너뛰고, 생성기가 null인 option은 통째로 건너뛴다)의
//   리플렉션 필드(기반 클래스 필드 포함, 최상위만)를 돌아 binding이 QueryParams(파생 포함)이고
//   이름이 있는 data provider 값을 모은다. EnvQueryNode 원소 배열 필드(Composite 자식)는 원소마다
//   같은 일을 한다. 같은 이름은 처음 요구한 형식이 기준이다.
// - 없는 이름은 끝에 더한다(값은 기본값 — Int는 float 값, Bool은 ±1 — 그 뒤
// ConfigureBlackboardKey).
//   있는 이름은 값·key를 둔다(형식이 바뀌었으면 형식·값을 새로, key를 비우고 다시 설정한다).
//   필요하지 않은 이름은 뺀다.
//
// 오류(앞 내용은 그대로일 수 있다): Borrow·형식·경로 읽기 오류, 노드가 너무 깊음 CapacityExceeded
// (Error 로그), 할당 실패.
//
// 사용 예:
//   if (auto collected = CollectEnvQueryParams(assets, access, query, node.eqsRequest.queryConfig);
//       !collected) { ... }
ROCKS_AI_API Result<void> CollectEnvQueryParams(ObjectRegistry& assets,
                                                const ObjectAccessContext& access,
                                                ObjectHandle query,
                                                Array<AiDynamicParam>& params) noexcept;

} // namespace rocks
