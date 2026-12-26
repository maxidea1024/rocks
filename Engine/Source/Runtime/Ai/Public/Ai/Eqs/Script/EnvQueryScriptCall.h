#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EnvQueryInstance;
class EnvQueryItemType;

// EQS 스크립트 객체를 부르는 동안의 문맥이다(UE CachedQueryInstance —
// Docs/Design/AiRuntime 14.15절). 실행 객체가 부르기 직전에 채우고 뒤에 되돌린다. query가 null이면
// 부르는 중이 아니다. 가리키는 것은 모두 그 호출 동안만 산다.
struct EnvQueryScriptCall {
    EnvQueryInstance* query = nullptr;
    // AddActor가 채우는 목록이다(ProvideActorsSet 안에서만).
    Array<ObjectHandle>* actors = nullptr;
    // AddLocation이 채우는 목록이다(ProvideLocationsSet 안에서만).
    Array<Vec3d>* locations = nullptr;
    // 생성기의 item 형식이다(DoItemGeneration 안에서만).
    const EnvQueryItemType* itemType = nullptr;
    // 생성기 노드의 context다.
    Guid context;
};

} // namespace rocks
