#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>

// 스켈레톤과 애니메이션 클립의 썸네일이다(Docs/Design/RocksStrata 52.4절 14).
namespace rocks::editor {

// 그림의 판이다(AssetThumbnailExtension::version). 그리는 법을 바꾸면 올린다.
inline constexpr uint32 SkeletonThumbnailVersion = 1;
inline constexpr uint32 AnimationThumbnailVersion = 1;

// args.subject(FindSkeletonMesh)를 기본 자세로 세우고 뼈를 겹쳐 그리는 일감을 만든다. 오류는
// MakeMeshThumbnail과 같다.
Result<UniquePtr<AssetThumbnailJob>> MakeSkeletonThumbnail(const AssetThumbnailArgs& args) noexcept;

// args.subject(FindClipMesh)를 클립 한가운데의 자세로 세우는 일감을 만든다. 오류는
// MakeMeshThumbnail과 같다.
Result<UniquePtr<AssetThumbnailJob>>
MakeAnimationThumbnail(const AssetThumbnailArgs& args) noexcept;

} // namespace rocks::editor
