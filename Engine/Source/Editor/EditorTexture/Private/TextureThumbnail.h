#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Rendering/ShellTexturePreview.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>
#include <Object/AssetId.h>

namespace rocks {

struct TextureRenderInfo;

} // namespace rocks

namespace rocks::editor {

// 텍스처 썸네일 그림의 판이다(AssetThumbnailExtension::version). 아래 그리는 법을 바꾸면 올린다.
inline constexpr uint32 TextureThumbnailVersion = 1;

// 썸네일 그림의 크기다: 비율을 지키고 긴 변이 maxSize다. 짧은 변은 1 이상이다(cube는 가로 십자로
// 펼친 크기). 크기를 모르는 텍스처는 0이다.
IntVec2 TextureThumbnailSize(const TextureRenderInfo& info, int32 maxSize) noexcept;

// 썸네일에 그릴 값이다(Docs/Design/RocksStrata 52.4절 4): 배열·volume은 첫 장, HDR은 노출 0이다.
// 알파는 UI 묶음 텍스처만 바둑판 위에 섞는다. 그 밖의 텍스처에서 알파는 색과 다른 자료일 때가 많다.
TexturePreviewView MakeTextureThumbnailView(AssetId texture, const TextureRenderInfo& info,
                                            IntVec2 size) noexcept;

// 텍스처 썸네일 일감을 만든다(AssetThumbnailExtension::make). 일감은 텍스처를 셸 텍스처 캐시에서
// 얻어 쥔다. 오류: 텍스처 그리기 서비스가 없음 NotReady, 캐시·할당 실패.
Result<UniquePtr<AssetThumbnailJob>> MakeTextureThumbnail(const AssetThumbnailArgs& args) noexcept;

} // namespace rocks::editor
