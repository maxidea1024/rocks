#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::bake_publish {

// 라이트맵 텍스처 이름의 끝 글자다. 게시마다 비어 있는 첫 글자를 쓰므로 대개 A와 B를 번갈아
// 쓴다(Docs/Design/Ignis 14.16.2절).
inline constexpr char FirstTextureLetter = 'A';
inline constexpr char LastTextureLetter = 'Z';

// Level 하나의 결과를 어디에 저장할지다.
struct PublishTarget {
    explicit PublishTarget(Allocator& allocator) noexcept
        : levelPath(allocator), dataPath(allocator) {
    }

    AssetId level;
    AssetId data;
    String levelPath;
    String dataPath;
    // LevelLightingData 패키지가 아직 없다. data는 미리 정한 id다.
    bool isNewData = false;
    // LevelAsset.lightingData가 이미 data를 가리킨다.
    bool isLinked = false;
    // LevelAsset.lightingData가 다른 Level도 쓰는 자료를 가리킨다. 그 자료는 건드리지 않으며,
    // data는 이 Level이 새로 쓸 자료이고 isLinked는 거짓이다.
    bool isShared = false;
};

// level의 결과를 저장할 LevelLightingData를 정한다: LevelAsset.lightingData가 가리키는 것, 없거나
// 다른 Level도 그것을 쓰면 `<레벨>_LightingData`, 그 이름을 다른 에셋이나 다른 Level이 쓰면
// `<레벨>_LightingData2`…다. 파일을 읽거나 쓰지 않는다.
//
// 실패(out.levelPath·dataPath 가운데 채운 마지막 것이 실패한 패키지다): NotFound(Level 파일이
// 없음), PermissionDenied(쓸 수 없는 마운트나 더 새 형식의 파일), AlreadyExists(같은 id나 경로의
// 파일이 둘), InvalidArgument(이름이 너무 긺), OutOfMemory.
Result<void> ResolvePublishTarget(EditorPackageSet& packages, AssetId level,
                                  PublishTarget& out) noexcept;

// level의 LevelAsset.lightingData다. level이 열려 있으면 저장하지 않은 값을 본다. 없으면 빈 id다.
AssetId FindLinkedData(EditorPackageSet& packages, AssetId level) noexcept;

// target의 자료가 만든 텍스처 가운데 지금 쓰지 않는 것의 경로를 out에 담는다. 도중에 멈춘 게시가
// 남긴 것과, 자료를 바꾼 뒤의 옛 텍스처다. 다른 Level이 쓰는 자료의 것은 담지 않는다. 실패:
// OutOfMemory.
Result<void> ListStaleTextures(EditorPackageSet& packages, const PublishTarget& target,
                               Array<String>& out) noexcept;

// 새 텍스처 이름의 끝 글자다. 그 글자의 라이트맵 텍스처가 하나도 없는 첫 글자다. 실패:
// AlreadyExists(모든 글자를 쓰고 있음), OutOfMemory.
Result<char> PickTextureLetter(const EditorPackageSet& packages,
                               const PublishTarget& target) noexcept;

} // namespace rocks::bake_publish
