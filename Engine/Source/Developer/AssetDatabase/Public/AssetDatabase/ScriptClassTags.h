#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>

// 에셋이 고른 Sparks 클래스의 색인 태그다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.8절). 에셋의
// 값에 든 클래스 참조(ClassRef)는 실행 중에 그 클래스의 객체를 만든다(예: 행동 트리의 스크립트 task
// 노드). 쿠커는 이 태그로 그 클래스가 함수에서 쓰는 에셋을 함께 상주시키고, 클래스 코드가 바뀌면 그
// 에셋을 다시 쿠킹한다. 네이티브 클래스는 남기지 않으므로 Sparks를 쓰지 않는 에셋의 태그는 없다.
namespace rocks {

// 태그 키다. 값은 클래스 TypeId의 Guid 표준 문자열이고, 클래스마다 태그 하나다.
inline constexpr StringView ScriptClassTagKey = "Asset.ScriptClass";

// package의 저장되는 객체 모두에서 Sparks 클래스를 모아 sink에 태그로 더한다. 담는 것은 값에 든
// ClassRef(배열·집합·사전의 키와 값·struct 멤버·InstancedStruct 내용 포함)와 객체 자신의
// 클래스다. EditorOnly 필드와 쿠킹에서 빠지는 객체(그 부분 트리 포함)는 보지 않는다. 등록되지 않은
// 클래스는 Sparks 클래스인지 알 수 없으므로 담는다(그런 값을 저장할 수 있는지는 writer가 정한다).
// allocator는 작업 메모리다.
//
// 사용 예(에디터 패키지 저장):
//   AssetTagSink tags(allocator);
//   if (auto collected = CollectScriptClassTags(registry, access, package, allocator, tags);
//       !collected) { return collected; }
//
// 오류: 값 순회의 오류, 타입 조회 오류, 할당 실패.
ROCKS_ASSETDATABASE_API Result<void>
CollectScriptClassTags(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle package, Allocator& allocator, AssetTagSink& sink) noexcept;

// entry의 tagKey 태그 값(TypeId Guid 문자열)을 out 끝에 더하고 해석하지 못한 값 수를 돌려준다.
//
// 사용 예:
//   Array<TypeId> classes(allocator);
//   auto invalid = AppendTypeTags(entry, ScriptClassTagKey, classes);
//
// 오류: 할당 실패.
ROCKS_ASSETDATABASE_API Result<uint32>
AppendTypeTags(const AssetIndexEntry& entry, StringView tagKey, Array<TypeId>& out) noexcept;

} // namespace rocks
