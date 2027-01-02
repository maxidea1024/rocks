#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>
#include <World/SceneComponent.h>

namespace rocks {

// 저장한 자료로 만드는 인스턴스 가운데 메시와 머티리얼이 같은
// 묶음이다(Docs/Design/Ignis 14.8.11절). 인스턴스는 들지 않는다.
// SavedInstanceSource::ReadInstances가 읽는다.
struct SavedInstanceGroup {
    explicit SavedInstanceGroup(Allocator& allocator) noexcept : overrideMaterials(allocator) {
    }

    // 묶음의 정체다: 에셋(식생 타입)과 거기 저장된 메시 조각의 번호, 그 조각의 몇째 변환인지다.
    // 건너뛴 조각도 번호를 차지하므로 앞의 조각이 비어도 뒤의 정체가 바뀌지 않는다.
    AssetId group;
    uint32 part = 0;
    uint32 partInstance = 0;
    // 위의 세 값이 같은 묶음이 자료에서 앞에 몇 번 나왔는지다. 인스턴스가 없어 내지 않은 묶음도
    // 센다: 그 묶음을 채우거나 비워도 뒤의 정체가 바뀌지 않는다. 보통 0이다.
    uint32 duplicate = 0;
    // 소스가 자료를 찾는 번호다. 저장하거나 키에 쓰지 않는다.
    uint32 block = 0;
    // 자료의 판이다. 목록을 얻은 뒤 자료가 바뀌었는지 ReadInstances가 견준다.
    uint64 revision = 0;
    // 인스턴스 수다.
    uint32 count = 0;
    // 이 조각(part)이 놓이는 자리 전부의 해시다. 화면에서 그리는 쪽이 같은 값을 만들 수 있어야
    // 한다. 구운 조명이 그 뒤로 고친 묶음을 가려내는 데 쓴다. partInstance가 0인 묶음에만 넣는다.
    ContentHash placedHash{};
    AssetId mesh;
    // 메시의 재질 칸마다 하나다. 빈 값이면 메시의 재질을 쓴다.
    Array<AssetId> overrideMaterials;
    ComponentMobility mobility = ComponentMobility::Static;
    bool castShadow = true;
    bool castStaticShadow = true;
    bool castShadowAsTwoSided = false;
    bool visibleInReflectionCaptures = true;
    // 게임의 밀도 배율에 따라 실제로 줄어든다.
    bool followsDensityScale = false;
    // 게임이 레벨을 로드할 때 버릴 수 있다.
    bool discardedOnLoad = false;
    bool includeInHlod = true;
    AssetId hlodLayer;
};

} // namespace rocks
