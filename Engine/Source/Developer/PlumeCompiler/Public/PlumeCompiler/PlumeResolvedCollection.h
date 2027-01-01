#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <PlumeCompiler/PlumeUserParameterDecl.h>

// 컬렉션 찾기가 돌려주는 매개변수 컬렉션 하나다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.4절). 스크립트가 "NPC.<namespace>.<이름>"으로 읽는 값의
// 선언이다.
//
// 사용 예:
//   auto found = resolver.ResolveCollection("Wind");
//   for (const PlumeUserParameterDecl& parameter : found.Value().parameters) { ... }
//
// 수명: 이름은 요청 등록표 NamePool의 이름이고 parameters는 찾기 구현이 쥔 배열이다 — 둘 다
// CompilePlumeSystem·ComputePlumeSystemCompileKey 호출 동안 살아 있고 바뀌지 않는다.
namespace rocks {

struct PlumeResolvedCollection {
    // 컬렉션 자산이다.
    AssetId asset;
    // 컬렉션의 namespace다(NPC. 없이, 컬렉션 철자).
    Name collectionNamespace;
    // 매개변수 선언이다(전체 이름 NPC.<namespace>.<이름>, 컬렉션 철자 — 타입은 static 아님).
    Span<const PlumeUserParameterDecl> parameters;
};

} // namespace rocks
