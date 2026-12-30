#pragma once

#include "LightmapTextureImage.h"
#include "PublishTarget.h"
#include "SavedLightmapTexture.h"

namespace rocks {

class AssetDatabaseLock;

} // namespace rocks

namespace rocks::bake_publish {

// 텍스처 하나를 만들어 저장하는 데 드는 것이다.
struct SaveLightmapTextureDesc {
    EditorPackageSet& packages;
    const AssetDatabaseLock& lock;
    const PublishTarget& target;
    LightmapTextureImage image;
    // LevelLightingData::atlases의 번호다.
    uint32 atlas = 0;
    char letter = FirstTextureLetter;
    bool compress = true;
};

// `<자료>_<종류><번호>_<글자>` 텍스처 패키지를 만들어 저장한다(Docs/Design/Ignis 14.16.2절).
// 패키지는 열린 채 남는다. desc.image.texels는 가져간다. out.path는 실패해도 채운다. out.id가 비어
// 있지 않으면 패키지가 만들어졌으므로 부르는 쪽이 지운다.
//
// 실패: InvalidArgument(그림의 크기가 맞지 않거나 이름이 너무 긺), 그 밖은
// EditorPackageSet::Create와 Save의 오류다.
Result<void> SaveLightmapTexture(const SaveLightmapTextureDesc& desc,
                                 SavedLightmapTexture& out) noexcept;

} // namespace rocks::bake_publish
