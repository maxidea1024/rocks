#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>

// 소리 에셋의 썸네일이다(Docs/Design/RocksStrata 52.4절 13).
namespace rocks::editor {

// 소리 썸네일 그림의 판이다(AssetThumbnailExtension::version). SoundWaveSummary의 그리는 법을
// 바꾸면 올린다.
inline constexpr uint32 SoundThumbnailVersion = 1;

// 소리 썸네일 일감을 만든다(AssetThumbnailExtension::make). 편집 패키지에서 원본의 자리와 형식만
// 읽고 바로 돌아온다. 원본을 읽어 줄이는 일은 워커가 한다. 오류: 편집 패키지나 워커가 없음
// NotReady, 원본이 없는 소리 Unsupported, 패키지 열기의 오류, 할당 실패.
Result<UniquePtr<AssetThumbnailJob>> MakeSoundThumbnail(const AssetThumbnailArgs& args) noexcept;

} // namespace rocks::editor
