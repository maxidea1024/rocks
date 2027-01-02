#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>
#include <PlantGraph/Parameters/PlantParameterTarget.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>

// 밖으로 낸 값을 노드의 설정 필드 하나에 쓴다(Docs/Design/Foliage 21.9절).
namespace rocks::plant {

// 쓰이는 값이다. 범위로 자르고 대신하는 값까지 고른 것이다.
struct PlantParameterValue {
    const PlantGraphParameter& parameter;
    double number = 0.0;
    const SoftObjectRef<Asset>& object;
};

class PlantParameterWriter {
public:
    PlantParameterWriter(Allocator& allocator, ObjectRegistry& objects,
                         const ObjectAccessContext& access) noexcept
        : allocator_(allocator), objects_(objects), access_(access) {
    }

    // value를 type 노드 node의 target 필드에 쓴다. 쓸 수 없으면 까닭을 돌려주고 노드는 그대로다.
    // 오류: 할당 실패처럼 자료의 잘못이 아닌 것.
    Result<PlantGraphProblemKind> Write(const PlantParameterValue& value,
                                        const PlantParameterTarget& target,
                                        const PlantNodeType& type,
                                        nodegraph::GraphNode& node) const noexcept;

private:
    Allocator& allocator_;
    ObjectRegistry& objects_;
    const ObjectAccessContext& access_;
};

} // namespace rocks::plant
