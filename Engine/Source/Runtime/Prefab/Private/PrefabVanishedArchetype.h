#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Prefab/PrefabArchetype.h>

// 이미 해석한 원형에서 사라진 선언 부분을 뺀다(Docs/Design/Prefab/39-VanishedSubobjects.ko.md
// 16.46.6절 "이미 펼친 인스턴스").
namespace rocks {

class Allocator;
class NamePool;
class TypeRegistry;

// archetype에 지금 클래스가 선언하지 않는 부분이 있는지다. 층 원형이면 펼친 결과만 본다(층은
// 호출자가 본다). 오류: 타입 조회의 NotFound 밖 오류.
Result<bool> HasVanishedPrefabNodes(TypeRegistry& types, const PrefabArchetype& archetype) noexcept;

// source(Editor 구성)를 임시 Registry에 올려 사라진 선언 부분을 빼고 자리를 옮긴 새 원형을 만든다.
// 에셋·해석 키·경로 표·진단은 source와 같고, 클래스에 새로 생긴 선언 부분이 뒤에 붙는다.
// layeredBase와 layered는 새 원형이 가질 층 재료다(층 원형이 아니면 비운다). source가 쥔 lease는 새
// 원형이 source를 붙잡아 잇는다.
//
// 스크립트 클래스가 있으면 지금 프로그램을 임시 Registry에 묶는다. 그래서 reload를 적용하는 도중이
// 아니라 끝난 뒤에 부른다. Game 스레드 전용이다. failure는 들어올 때 비운다.
//
// 오류(failure 진단): null 원형·Editor 구성이 아님 InvalidArgument(Error 로그), 펼치기의 오류
// (ResolvePrefabResolveInput과 같다), 할당 실패.
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
RefreshVanishedPrefabArchetype(Allocator& allocator, TypeRegistry& types, NamePool* names,
                               const SharedPtr<const PrefabArchetype>& source,
                               const SharedPtr<const PrefabArchetype>& layeredBase,
                               Span<const PrefabLayeredNested> layered,
                               AssetDiagnostic* failure) noexcept;

} // namespace rocks
