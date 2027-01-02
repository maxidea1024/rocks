#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>
#include <PropertyBinding/PropertyBindingSegment.h>

// 그래프가 밖으로 낸 값의 목록을 고친다(Docs/Design/Foliage 21.9절). 객체를 모른다. 실패하면 목록은
// 그대로다.
namespace rocks::plant {

// 목록에서 넣을 곳 하나의 자리다.
struct PlantParameterPlace {
    static constexpr usize None = NumericLimits<usize>::Max();

    usize parameter = None;
    usize target = 0;

    bool IsFound() const noexcept {
        return parameter != None;
    }
};

// node의 path 필드에 넣는 값을 찾는다.
ROCKS_PLANTGRAPHTOOLS_API PlantParameterPlace
FindPlantParameter(Span<const PlantGraphParameter> parameters, const Guid& node,
                   Span<const PropertyBindingSegment> path) noexcept;

// parameter를 끝에 더한다. 같은 이름이 있으면 뒤에 번호를 붙인다("Height 2"). 오류: 할당 실패.
ROCKS_PLANTGRAPHTOOLS_API Result<void> AddPlantParameter(Array<PlantGraphParameter>& parameters,
                                                         PlantGraphParameter&& parameter) noexcept;

// index의 이름을 name으로 바꾼다. 앞뒤의 빈칸은 뺀다. 오류: 없는 index나 빈 이름 InvalidArgument,
// 다른 값과 같은 이름 AlreadyExists, 할당 실패.
ROCKS_PLANTGRAPHTOOLS_API Result<void> RenamePlantParameter(Array<PlantGraphParameter>& parameters,
                                                            usize index, StringView name) noexcept;

// id의 값을 node의 path 필드에도 넣는다. 오류: 없는 id NotFound, 이미 값이 있는 필드
// AlreadyExists, 할당 실패.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
ConnectPlantParameter(Array<PlantGraphParameter>& parameters, const Guid& id, const Guid& node,
                      Span<const PropertyBindingSegment> path) noexcept;

// document에 없는 노드로 가는 넣을 곳을 모두 지운다. 값은 남는다. 바뀌었는지를 돌려준다.
ROCKS_PLANTGRAPHTOOLS_API bool
DropPlantParameterTargets(Array<PlantGraphParameter>& parameters,
                          const nodegraph::GraphDocument& document) noexcept;

// parameter 형식의 값을 field 형식의 필드에 넣을 수 있는지다. 정수는 실수 필드에도 들어간다.
ROCKS_PLANTGRAPHTOOLS_API bool CanSetPlantField(PlantParameterType parameter,
                                                PlantParameterType field) noexcept;

} // namespace rocks::plant
