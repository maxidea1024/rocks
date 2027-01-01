#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

// 클래스에서 선언이 사라진 Component의 자리를 옮긴다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.5절).
namespace rocks {

class Allocator;
class ConstructionContext;

// 사라진 root 하나와 그 자리를 이어받은 것이다.
struct ReplacedVanishedRoot {
    // 사라진 root의 graph 노드 번호다(0부터).
    uint32 vanished = 0;
    // 새 클래스의 root 선언이다.
    ObjectHandle root{};
};

// graph(NodeTable이 있는 graph byte)를 transaction에 읽은 뒤, 소유 클래스가 더는 선언하지 않아
// 만들지 않은 Component(ObjectGraphLoadOptions::skipMissingSubobjects)가 root이거나 부착 부모이던
// 것을 다시 잇는다. 필드를 적용한 뒤, 공개(Commit)와 World 편입 전에 부른다. 사라진 것이 없으면
// 아무것도 하지 않는다.
//
// nodes는 graph 노드마다 만든 객체다(만들지 않은 자리는 null). imports는 graph를 읽을 때 준 외부
// 참조 목록이다(없으면 비운다). replaced를 주면 규칙 1을 쓴 root마다 한 줄을 끝에 더한다.
//
// 규칙:
//   1. 사라진 것이 Actor의 root였으면 새 클래스의 root 선언이 그 상대 transform·절대 플래그·부착
//      부모·socket을 이어받는다.
//   2. 선언 Component가 사라진 형제 선언에 붙어 있었으면 새 클래스가 정한 부모에 붙고 상대 값을
//      지킨다.
//   3. 그 밖에 사라진 것에 붙어 있던 Component는 사라진 것을 가졌던 Actor의 root에 월드 위치를
//      지키며 붙는다.
//   4. 붙을 root가 없거나, 붙이면 순환이거나, Static을 Static이 아닌 부모에 붙여야 하면 떼고 월드
//      위치를 지킨다.
//
// 오류: nodes 수가 graph의 노드 수와 다름 InvalidArgument, graph 손상 CorruptData, 할당 실패
// OutOfMemory. 실패하면 일부만 옮겨졌을 수 있으므로 transaction을 되돌린다.
//
// 사용 예(본문을 읽는 쪽의 prepare 콜백):
//   if (!stage.VanishedNodes().IsEmpty()) {
//       if (auto placed = RelocateVanishedComponents(allocator, transaction, body, nodes); !placed)
//       {
//           return placed;
//       }
//   }
ROCKS_WORLD_API Result<void>
RelocateVanishedComponents(Allocator& allocator, ConstructionContext& transaction,
                           Span<const uint8> graph, Span<const ObjectHandle> nodes,
                           Span<const ObjectHandle> imports = {},
                           Array<ReplacedVanishedRoot>* replaced = nullptr) noexcept;

} // namespace rocks
