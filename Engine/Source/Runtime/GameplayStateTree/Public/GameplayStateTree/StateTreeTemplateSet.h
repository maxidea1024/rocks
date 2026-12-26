#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// StateTree 에셋 root와, 거기서 LinkedAsset 상태와 노드로 닿는 에셋들의 template을 out에 만든다
// (Docs/Design/StateTree 12.7절). out은 비어 있어야 하고 0번이 root다. behavior tree task나 Smart
// Object의 행동처럼 다른 에셋의 실행 사본을 만들면서 tree까지 만드는 쪽이 쓴다. 닿는 에셋 하나를
// 만들지 못하면 Warning 뒤 빼고, 그 상태를 고를 때 실행기가 오류를 남긴다. 오류: root의 만들기
// 오류(BuildStateTreeTemplate — 원인은 그것이 남긴다), 할당 실패.
//
// 사용 예:
//   Array<SharedPtr<const StateTreeTemplate>> trees(allocator);
//   if (auto built = BuildStateTreeTemplates(assets, access, root, allocator, trees); !built) {
//       return built;
//   }
//   (void)data.Initialize(trees[0]);
//   (void)data.SetLinkedTemplates(trees.View());
ROCKS_GAMEPLAYSTATETREE_API Result<void>
BuildStateTreeTemplates(ObjectRegistry& assets, const ObjectAccessContext& access,
                        ObjectHandle root, Allocator& allocator,
                        Array<SharedPtr<const StateTreeTemplate>>& out) noexcept;

} // namespace rocks
