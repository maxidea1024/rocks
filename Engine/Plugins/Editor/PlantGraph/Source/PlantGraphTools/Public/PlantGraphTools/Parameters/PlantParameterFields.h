#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>
#include <PlantGraphTools/Parameters/PlantParameterField.h>

// 노드의 설정 필드를 밖으로 내는 일이다(Docs/Design/Foliage 21.9절).
//
// 사용 예:
//   Array<PlantParameterField> fields(allocator);
//   if (auto listed = ListPlantParameterFields(types, settingsType, fields); !listed) { ... }
//   PlantGraphParameter parameter(allocator);
//   auto filled = FillPlantParameter(allocator, objects, access, settingsType, node, fields[0],
//                                    parameter);
namespace rocks::plant {

// settings struct에서 낼 수 있는 필드를 선언 차례로 out에 더한다. 사람이 고칠 수 있는 수, 켜고
// 끄기, 메시, 머티리얼이다. 안쪽 묶음에는 들어가고 배열에는 들어가지 않는다. 오류: 등록하지 않은
// 형식, 할당 실패.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
ListPlantParameterFields(TypeRegistry& types, TypeId settings,
                         Array<PlantParameterField>& out) noexcept;

// out을 node의 field를 내는 새 값으로 채운다. 지금 값이 기본값이 되고 넣을 곳은 그 필드 하나다.
// 범위는 메타데이터의 것이고, 없는 쪽은 0과 지금 값의 두 배를 담게 정한다. id와 이름도 정하지만
// 이름이 겹치는지는 보지 않는다. objects의 소유 스레드에서 부른다. 오류: 읽을 수 없는 설정, 할당
// 실패.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
FillPlantParameter(Allocator& allocator, ObjectRegistry& objects, const ObjectAccessContext& access,
                   TypeId settings, const nodegraph::GraphNode& node,
                   const PlantParameterField& field, PlantGraphParameter& out) noexcept;

} // namespace rocks::plant
