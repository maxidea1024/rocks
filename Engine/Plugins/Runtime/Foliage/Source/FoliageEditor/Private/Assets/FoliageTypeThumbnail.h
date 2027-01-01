#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>

namespace rocks {

// 식생 타입 썸네일 그림의 판이다(AssetThumbnailExtension::version). 놓는 법을 바꾸면 올린다.
inline constexpr uint32 FoliageTypeThumbnailVersion = 1;

// 식생 타입 둘의 썸네일 일감을 만든다(AssetThumbnailExtension::make — Docs/Design/Foliage 11.12절).
// 정적 메시 타입은 그 메시를 타입의 재질로, 액터 타입은 그 클래스의 Actor를 무대에 놓고 찍는다.
// 메시나 클래스가 비었거나 보일 메시가 없으면 일감이 Unsupported로 끝나고, 종류의 아이콘이 남는다.
// 오류: AssetManager나 무대가 없음 NotReady, 로드 요청의 오류, 할당 실패.
//
// 사용 예:
//   {.make = editor::AssetThumbnailMaker::CreateLambda(
//        [](const editor::AssetThumbnailArgs& args) noexcept {
//            return MakeFoliageTypeThumbnail(args);
//        })}
Result<UniquePtr<editor::AssetThumbnailJob>>
MakeFoliageTypeThumbnail(const editor::AssetThumbnailArgs& args) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
