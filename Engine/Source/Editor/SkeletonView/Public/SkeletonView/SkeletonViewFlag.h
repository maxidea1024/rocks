#pragma once

#include <Base/Types.h>

namespace rocks::editor {

struct SkeletonViewSettings;

// 메뉴에서 뒤집을 수 있는 보기 옵션이다(SkeletonViewSettings의 bool 필드).
enum class SkeletonViewFlag : uint8 {
    FlattenWhenFiltering,
    HideParentsWhenFiltering,
    ShowBoneIndex,
    MultiColorBones
};

// settings에서 flag의 값이다.
//
// 사용 예:
//   if (IsSkeletonViewFlagSet(source.Options(), SkeletonViewFlag::ShowBoneIndex)) { ... }
ROCKS_SKELETONVIEW_API bool IsSkeletonViewFlagSet(const SkeletonViewSettings& settings,
                                                  SkeletonViewFlag flag) noexcept;

} // namespace rocks::editor
