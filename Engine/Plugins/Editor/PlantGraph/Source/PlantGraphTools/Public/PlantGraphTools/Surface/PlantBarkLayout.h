#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Interval.h>
#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.h>
#include <PlantGraphTools/Surface/PlantImageSize.h>

// 나무껍질 시트에서 띠가 놓이는 자리다(Docs/Design/Foliage 20.5절). 줄기의 UV와 굽기가 같은 것을
// 쓴다.
namespace rocks::plant {

// 띠 하나의 자리다. 단위는 시트의 픽셀이고 끝은 들지 않는다.
struct PlantBarkArea {
    uint32 left = 0;
    uint32 right = 0;
    // 여유를 뺀, 가지에 보이는 곳이다.
    uint32 innerLeft = 0;
    uint32 innerRight = 0;

    // 시트의 변이 resolution일 때 가지에 보이는 U다.
    Interval<float> RangeIn(uint32 resolution) const noexcept {
        const auto side = static_cast<float>(resolution);
        return Interval<float>(static_cast<float>(innerLeft) / side,
                               static_cast<float>(innerRight) / side);
    }
};

enum class PlantBarkFault : uint8 {
    None,
    // 띠가 없다.
    NoStrips,
    // 띠에 그림이 없다.
    EmptyStrip,
    // 한 띠에 같은 채널이 둘 있다.
    RepeatedChannel,
    // Custom 채널에 이름이 없다.
    UnnamedChannel,
    // 띠의 안쪽이 너무 좁아 그림이 들지 않는다.
    TooNarrow,
    // 띠들이 시트보다 넓다. 처음 넘친 띠다.
    TooWide
};

struct PlantBarkProblem {
    PlantBarkFault fault = PlantBarkFault::None;
    // 띠의 색인이다.
    uint32 strip = 0;
};

// 그림을 읽지 않고 알 수 있는 잘못이다.
ROCKS_PLANTGRAPHTOOLS_API PlantBarkProblem
CheckPlantBark(const PlantBarkSheetSettings& settings) noexcept;

// 띠를 왼쪽부터 놓는다. sizes는 띠마다 첫 그림의 크기다. settings는 CheckPlantBark를 통과했다.
//
// 오류: 놓을 수 없으면 InvalidArgument와 problem, 할당 실패. 실패하면 areas는 버린다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> PlacePlantBark(const PlantBarkSheetSettings& settings,
                                                      Span<const PlantImageSize> sizes,
                                                      Array<PlantBarkArea>& areas,
                                                      PlantBarkProblem& problem) noexcept;

} // namespace rocks::plant
