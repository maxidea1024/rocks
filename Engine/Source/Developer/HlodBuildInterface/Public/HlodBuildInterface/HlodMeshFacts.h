#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>
#include <World/SceneComponent.h>

namespace rocks {

// 소스 메시에서 빌더가 쓰는 값이다(Docs/Design/Hlod 4.1절). 굽기가 메시를 열어 채우므로 빌더는
// 에셋을 열지 않고 작업 스레드에서 돈다.
struct HlodMeshFacts {
    explicit HlodMeshFacts(Allocator& allocator) noexcept : lodScreenSizes(allocator) {
    }

    AssetId mesh;
    // 메시의 모양을 정하는 내용의 해시다(3.5절 "내용 해시"). key에 든다.
    ContentHash content;
    // 메시의 지역 상자(cm)다.
    ComponentBounds bounds;
    // 빌드한 LOD마다 그 LOD가 시작되는 화면 크기다(0번이 가장 자세하다). 구하려면 LOD를 모두
    // 빌드해야 하므로 HlodBuilder::UsesLodScreenSizes가 참일 때만 채운다. content와 프로필이 정하는
    // 값이라 key에는 들지 않는다.
    Array<float> lodScreenSizes;
    // Polyte로 그리는 메시인지다.
    bool hasPolyte = false;
};

} // namespace rocks
