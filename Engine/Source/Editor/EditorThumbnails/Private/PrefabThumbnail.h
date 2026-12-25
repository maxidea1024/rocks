#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>

// Prefab의 썸네일이다(Docs/Design/RocksStrata 52.4절 15, UE BlueprintThumbnailRenderer).
namespace rocks::editor {

// Prefab 썸네일 그림의 판이다(AssetThumbnailExtension::version). 놓는 법을 바꾸면 올린다.
inline constexpr uint32 PrefabThumbnailVersion = 1;

// Prefab 썸네일 일감을 만든다(AssetThumbnailExtension::make). Prefab을 로드해 무대에 한 벌 놓고,
// 보이는 메시를 모두 담도록 카메라를 맞춘다. 보이는 메시가 없으면 일감이 Unsupported로 끝난다.
// 오류: AssetManager나 무대가 없음 NotReady, 로드 요청의 오류, 할당 실패.
Result<UniquePtr<AssetThumbnailJob>> MakePrefabThumbnail(const AssetThumbnailArgs& args) noexcept;

} // namespace rocks::editor
