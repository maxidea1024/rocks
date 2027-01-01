#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ClassDefaults.h>
#include <Prefab/PrefabArchetype.h>
#include <WorldBody/WorldBodyTypes.h>

// 클래스에서 선언이 사라진 부분을 가진 prefab 본문을 해석 전에 정리한다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.6절).
namespace rocks {

class Allocator;
class NamePool;
class TypeRegistry;

// rows(본문의 선언 subobject 표)에 지금 클래스가 선언하지 않는 것이 있는지다. 등록되지 않은 소유
// 타입의 행은 세지 않는다. 어느 스레드에서나 부른다. 오류: 타입 조회의 NotFound 밖 오류.
//
// 사용 예:
//   auto vanished = HasVanishedPrefabSubobjects(types, input.bodySubobjects.View());
//   if (vanished && vanished.Value()) { ... }
ROCKS_PREFAB_API Result<bool>
HasVanishedPrefabSubobjects(TypeRegistry& types, Span<const WorldBodySubobject> rows) noexcept;

// 편집기 입력 input의 본문에 사라진 선언 부분이 있으면 그것을 뺀 본문으로 바꾼다. 없거나, Cooked
// 구성이거나, 본문이 비었으면 아무것도 하지 않는다. 파일은 바꾸지 않으므로 선언을 되돌리고 다시
// 해석하면 값이 돌아온다.
//
// 하는 일:
//   - 본문을 임시 Registry에 올리고 사라진 것의 자리를 옮긴 뒤(RelocateVanishedComponents) 다시
//     쓴다. body·nodeInfo·bodyTypes·bodySubobjects·objectCount가 바뀐다.
//   - 클래스에 새로 생긴 선언 부분을 본문 끝에 더한다.
//   - 본문 → 중첩 참조 행의 번호를 맞추고, 가리키던 쪽이 사라진 행은 Warning을 남기고 버린다.
//   - 대상이 사라진 주소 별칭을 버린다.
//   - 이어받은 root의 주소, 빈 필수 필드, 바뀐 기본값을 input.refresh에 적는다.
//
// 해석(ResolvePrefabArchetype)과 본문을 직접 여는 편집 세션은 그 전에 부른다. 두 번 불러도 된다.
// ResolvePrefabResolveInput과 GetPrefabArchetype은 스스로 부른다. names는 이 입력을 만든 Registry의
// 이름 pool이고, 정리할 것이 있을 때만 쓴다. 본문의 모양이 잘못되었으면 그대로 두어 해석이 그
// 오류를 낸다. 실패하면 input을 다시 쓰지 않는다. failure는 들어올 때 비운다.
//
// 사용 예:
//   if (auto refreshed = RefreshVanishedPrefabInput(allocator, types,
//                                                   ClassDefaultsConfiguration::Editor, names,
//                                                   input, &diagnostic);
//       !refreshed) {
//       return refreshed;
//   }
//   auto archetype = ResolvePrefabArchetype(allocator, types, ClassDefaultsConfiguration::Editor,
//                                           Move(input), &diagnostic);
//
// 오류(failure 진단): 정리할 것이 있는데 names가 null InvalidArgument(Error 로그), 살아 있는 노드의
// 타입이 등록되지 않음 NotFound, CheckWorldBodyTables·WorldBody 해석·인코딩의 오류, 할당 실패.
ROCKS_PREFAB_API Result<void> RefreshVanishedPrefabInput(Allocator& allocator, TypeRegistry& types,
                                                         ClassDefaultsConfiguration configuration,
                                                         NamePool* names,
                                                         PrefabArchetypeInput& input,
                                                         AssetDiagnostic* failure) noexcept;

} // namespace rocks
