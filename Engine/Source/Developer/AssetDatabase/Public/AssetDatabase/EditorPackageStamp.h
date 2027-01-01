#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Base/Types.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

// 패키지 하나를 읽었을 때의 상태다. 나중 상태와 견주어 다시 읽어야 하는지 정한다. 끄는 중인 값은
// 편집 세대를 올리지 않으므로 그 편집이 끝난 뒤에 달라진다.
//
// 사용 예:
//   const EditorPackageStamp seen = StampEditorPackage(packages, clipId);
//   ...
//   if (!SameEditorPackageContent(seen, StampEditorPackage(packages, clipId))) { /* 다시 읽는다 */
//   }
struct EditorPackageStamp {
    AssetId id{};
    // 열린 패키지의 편집 세대다(닫혔으면 0).
    uint64 generation = 0;
    // 저장된 파일의 지문이다(색인에 없으면 빈 값).
    PackageFingerprint saved{};
    // 저장하지 않은 편집이 있는지다(EditorPackageInfo::HasUnsavedContent).
    bool edited = false;
};

// id 패키지의 지금 상태다. packages의 소유 스레드에서 부른다.
ROCKS_ASSETDATABASE_API EditorPackageStamp StampEditorPackage(const EditorPackageSet& packages,
                                                              AssetId id) noexcept;

// 두 때의 내용이 같은지다. 저장하지 않은 편집이 없으면 여닫기는 내용을 바꾸지 않는다.
ROCKS_ASSETDATABASE_API bool SameEditorPackageContent(const EditorPackageStamp& left,
                                                      const EditorPackageStamp& right) noexcept;

} // namespace rocks
