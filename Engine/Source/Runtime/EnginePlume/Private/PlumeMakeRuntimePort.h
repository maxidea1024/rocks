#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeMeshBoundsLookup.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 포트 실행 객체 하나를 만드는 입력이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.4절). kind·owner는 로그 이름이다("Plume {kind}
// {owner} port {번호}" — kind 예: "system", "parameter collection"). warnedMeshes는 한 번 읽기의
// 포트 경고 묶음이다(09.14절 9.14.3).
struct PlumeRuntimePortInput {
    StringView kind;
    StringView owner;
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    const PlumeMeshBoundsLookup* meshBounds = nullptr;
    Array<ObjectHandle>* warnedMeshes = nullptr;
};

// 포트 근원 하나의 실행 객체를 만든다(9.10.7절 — 실행 데이터의 Object·User 포트와 컬렉션의
// DataPort 매개변수가 같이 쓴다). 렌더러 정보 포트가 메시 경계를 읽도록 meshBounds를, 경고 이름으로
// "{owner} port {index}"를 넘긴다. 객체 없음·class 다름은 CorruptData다. 실패는 Error 로그다.
// 오류: CorruptData, 포트 초기화 오류, 할당 실패.
Result<UniquePtr<PlumePortRuntime>> PlumeMakeRuntimePort(const PlumeRuntimePortInput& input,
                                                         PlumeTypeId type, StringView name,
                                                         usize index, ObjectHandle object) noexcept;

} // namespace rocks
