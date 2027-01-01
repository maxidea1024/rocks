#pragma once

#include <AssetRuntime/PackageFormat.h>
#include <Base/Types.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::bake_validity {

// 에셋 내용이 그대로인지 보는 값이다(Docs/Design/Ignis 14.9.10절 "표식", 결정 IGD64). 고친 뒤
// 저장하지 않은 패키지는 (패키지 handle, 편집 세대), 그 밖은 파일 지문이다. 열린 깨끗한 패키지와
// 닫힌 패키지가 같은 값이라 열고 닫기만 해서는 달라지지 않는다. 여는 동안 원본을 다시 지은
// 패키지도 고친 것이 아니다.
struct AssetStamp {
    enum class Kind : uint8 {
        // 열려 있지도 색인에 있지도 않다.
        Missing,
        File,
        Edited
    };

    Kind kind = Kind::Missing;
    PackageFingerprint file{};
    ObjectHandle package{};
    uint64 generation = 0;

    friend bool operator==(const AssetStamp&, const AssetStamp&) noexcept = default;
};

// asset의 지금 표식이다. 패키지를 열지 않는다.
AssetStamp ReadAssetStamp(const EditorPackageSet& packages, AssetId asset) noexcept;

} // namespace rocks::bake_validity
