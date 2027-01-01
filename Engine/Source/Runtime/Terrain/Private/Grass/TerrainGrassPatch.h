#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Grass/TerrainGrassLayout.h>
#include <Terrain/Grass/TerrainGrassMap.h>
#include <Terrain/TerrainAllocator.h>

#include "TerrainGrassSection.h"
#include "TerrainGrassTypeValues.h"

namespace rocks {

// 지형 component 하나에 grass 이름 하나의 variety 하나를 놓은 것이다. 이름과 variety 번호로 찾는다.
struct TerrainGrassPatch {
    NameKey grass;
    int32 variety = 0;
    // 재정의까지 푼 종류다.
    AssetId type;
    SharedPtr<const TerrainGrassTypeValues> values;
    // 배치에 쓰는 grass map과 지형의 scale이다. 새 종류를 읽는 동안 남겨 둔 patch는 component의
    // 지금 값과 다를 수 있다.
    SharedPtr<const TerrainGrassMap> map;
    Vec3d scale = Vec3d::One();

    TerrainGrassLayout layout;
    uint32 haltonStart = 1;
    // 배치 입력의 판이다. 입력이 바뀔 때마다 새 번호를 받는다.
    uint64 revision = 0;
    // 품질과 배율을 푼 흐려지기 시작하는 거리와 그리지 않는 거리(cm)다.
    float startCullDistance = 0.0f;
    float endCullDistance = 0.0f;

    // 구역마다의 상태다(행 우선). 가까이 올 때 채운다.
    Array<TerrainGrassSection> sections{TerrainAllocator()};
    // 구역의 나눔이나 메시가 달라지기 전의 컴포넌트다. 비어 있지 않으면 sections의 컴포넌트는
    // 숨어 있고, 필요한 구역이 다 놓인 프레임에 자리를 바꾼다.
    Array<ObjectHandle> retired{TerrainAllocator()};

    // 숨은 동안, 기다리는 구역이 모두 실패한 것뿐이면 그 까닭이다.
    ErrorCode swapError = ErrorCode::None;

    // 새로 고치는 동안만 쓴다: 이번에도 있는 patch다.
    bool kept = false;

    const TerrainGrassVarietyValues& Values() const noexcept {
        return values->varieties[static_cast<usize>(variety)];
    }

    bool IsHidden() const noexcept {
        return !retired.IsEmpty();
    }
};

} // namespace rocks
