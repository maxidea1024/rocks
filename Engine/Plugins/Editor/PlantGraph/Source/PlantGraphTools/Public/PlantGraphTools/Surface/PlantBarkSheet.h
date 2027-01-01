#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Interval.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Material/MaterialBase.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraphTools/Surface/PlantHeightMap.h>

namespace rocks::plant {

// 가지의 겉에 보이는 띠 하나다.
struct PlantBarkSlice {
    // 시트에서 보이는 U다.
    Interval<float> uRange = Interval<float>(0.0f, 1.0f);
    // 가지를 따라 둘레만큼 갈 때 V가 느는 만큼이다. 그림의 가로세로 비율을 지킨다.
    float vPerTurn = 1.0f;
    // 보이는 곳과 시트의 높이에 그림이 되풀이되는 수다.
    float tilesAround = 1.0f;
    float tilesAlong = 1.0f;
    // 띠의 Displacement 원본이다. 없으면 null이다.
    SharedPtr<const PlantHeightMap> heights;
};

// 줄기 메시가 읽는 나무껍질 시트다(Docs/Design/Foliage 20.5절). Bark Sheet 노드가 만든다. 만든 뒤
// 바뀌지 않아 여러 스레드가 함께 읽는다.
struct PlantBarkSheet {
    explicit PlantBarkSheet(Allocator& allocator) noexcept
        : material(allocator), slices(allocator) {
    }

    // 비었으면 머티리얼 항목의 것을 쓴다.
    SoftObjectRef<MaterialBase> material;
    // 번호가 머티리얼 항목의 번호다.
    Array<PlantBarkSlice> slices;
};

} // namespace rocks::plant
