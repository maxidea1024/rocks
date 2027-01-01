#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>

// 글꼴 에셋의 썸네일이다(Docs/Design/Font 17.8절).
namespace rocks::editor {

// 글꼴 썸네일 그림의 판이다(AssetThumbnailExtension::version). FontThumbnailPaint의 그리는 법을
// 바꾸면 올린다.
inline constexpr uint32 FontThumbnailVersion = 1;

// 글꼴 썸네일 일감을 만든다(AssetThumbnailExtension::make). On Demand는 에셋 이름을 기본 typeface의
// entry마다 한 줄씩, Prebaked는 첫 페이지다. UI 스레드는 편집 패키지에서 설정과 원본의 자리만 읽고,
// 읽기와 그리기는 워커가 한다. 저장하지 않은 편집도 보인다. 읽지 못하는 face는 로그를 남기고
// 건너뛴다. 오류: 편집 패키지나 워커가 없음 NotReady, 그림이 없는 글꼴(엔진의 기본 글꼴을 씀, 쓸 수
// 있는 entry가 없음, 첫 페이지가 끊김) Unsupported, 패키지 열기의 오류, 할당 실패.
Result<UniquePtr<AssetThumbnailJob>> MakeFontThumbnail(const AssetThumbnailArgs& args) noexcept;

} // namespace rocks::editor
