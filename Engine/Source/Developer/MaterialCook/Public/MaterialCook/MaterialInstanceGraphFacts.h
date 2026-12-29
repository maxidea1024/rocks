#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 인스턴스의 파라미터 목록을 만들며 알게 된 것이다(Docs/Design/MaterialEditor 15.5절 —
// ListMaterialInstanceParameters가 채운다).
struct MaterialInstanceGraphFacts {
    explicit MaterialInstanceGraphFacts(Allocator& allocator) noexcept
        : assets(allocator), sceneTextures(allocator) {
    }

    // 목록을 정한 다른 에셋이다: 부모 사슬, 함수와 텍스처, 그 부모. 하나라도 바뀌면 목록을 다시
    // 만든다. 같은 에셋이 되풀이될 수 있다. 목록을 만들지 못했어도 그때까지 읽은 것이 있다.
    Array<AssetId> assets;
    // 그래프가 읽는 사용자 scene texture의 이름이다(User Scene Texture 노드 — 이름 순, 중복 없음).
    Array<Name> sceneTextures;
    // 그래프가 SubsurfaceProfile, SpecularProfile, ToonProfile 에셋을 읽는다(부르는 함수와
    // 레이어까지 — 저장된 참조 표가 아니라 지금 그래프).
    bool usesSubsurfaceProfile = false;
    bool usesSpecularProfile = false;
    bool usesToonProfile = false;
};

} // namespace rocks
