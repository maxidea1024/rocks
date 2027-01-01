#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageSettings.h>
#include <FoliageTools/Surface/FoliageSurfaceFilter.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 획 하나에 쓰는 붓의 설정이다(Docs/Design/Foliage 9.7절). 획을 시작할 때 넘기고 도중에 바꾸지
// 않는다.
struct FoliagePaintSettings {
    // 종류의 밀도에 곱해 그만큼까지 칠한다(0–1).
    float paintDensity = 1.0f;
    // 종류의 밀도에 곱해 그만큼만 남기고 지운다(0–1). 0이면 모두 지운다.
    float eraseDensity = 0.0f;
    FoliageSurfaceFilter filter;
    // 새 식생을 둘 Level이다. null이면 바닥의 Level이고, 바닥이 없으면 FoliageDefaultLevel이다.
    ObjectHandle level;
    // 새 식생을 받을 칸의 값이다(FoliageCellKey). gridSize는 프로젝트 설정(FoliageSettings)의
    // 것이다.
    int32 gridSize = FoliageSettings::DefaultGridSize;
    Name runtimeGrid;
    Array<SoftObjectRef<Object>> worldLayers{FoliageAllocator()};
};

} // namespace rocks
