#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

// 레벨 하나의 굽기 결과를 어디에 둘지다(Docs/Design/Hlod 2.4절).
struct HlodPublishTarget {
    explicit HlodPublishTarget(Allocator& allocator) noexcept
        : levelPath(allocator), dataPath(allocator), folder(allocator), unreadFiles(allocator) {
    }

    AssetId level;
    // 굽기 결과(LevelHlodData)의 id다. 레벨의 id에서 나온다.
    AssetId data;
    String levelPath;
    String dataPath;
    // HLOD 레벨과 새 에셋을 두는 폴더다.
    String folder;
    // 자료의 파일이 아직 없다.
    bool isNewData = false;
    // 레벨이 이미 data를 가리킨다.
    bool isLinked = false;
    // 자료일 수 있는데 읽지 못한 파일이다. 하나라도 있으면 아무것도 저장하지 않는다.
    Array<String> unreadFiles;
};

// level의 결과를 둘 곳을 정한다. 파일을 읽거나 쓰지 않는다.
//
// 사용 예:
//   HlodPublishTarget target(allocator);
//   auto resolved = ResolveHlodPublishTarget(allocator, packages, level, target);
//   if (!resolved && !target.unreadFiles.IsEmpty()) { ... HlodDataUnreadable ... }
//
// 오류: CorruptData(자료를 읽지 못했을 수 있다 — unreadFiles), NotFound(레벨의 파일이 없다),
// PermissionDenied(레벨이나 자료를 쓸 수 없다), AlreadyExists(같은 id의 파일이 둘이거나 빈 이름이
// 없다), InvalidArgument(자료의 id를 다른 종류의 에셋이 쓰거나 이름이 너무 길다), 할당 실패.
ROCKS_HLODBUILD_API Result<void> ResolveHlodPublishTarget(Allocator& allocator,
                                                          EditorPackageSet& packages, AssetId level,
                                                          HlodPublishTarget& out) noexcept;

// 새 에셋의 경로 `<folder>/<stem>_<A–Z>`다. 아직 아무도 쓰지 않는 첫 글자를 고른다. 게시된 파일을
// 덮어쓰지 않게 하는 규칙이다(Docs/Design/Hlod 3.6절). 저장해 이름을 차지한 뒤에 다음 것을 고른다.
//
// 사용 예:
//   auto path = PickHlodAssetPath(allocator, packages, target.folder.View(), "Level");
//
// 오류: AlreadyExists(스물여섯 글자를 모두 쓴다), InvalidArgument(이름이 너무 길다), 할당 실패.
ROCKS_HLODBUILD_API Result<String> PickHlodAssetPath(Allocator& allocator,
                                                     const EditorPackageSet& packages,
                                                     StringView folder, StringView stem) noexcept;

} // namespace rocks
