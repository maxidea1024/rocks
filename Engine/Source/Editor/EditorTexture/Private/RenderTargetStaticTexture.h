#pragma once

#include "RenderTargetCaptures.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Texture/TextureEnums.h>

namespace rocks::editor {

class EditorAssetSession;

// 이름 뒤에 붙이는 글이다.
inline constexpr StringView RenderTargetStaticTextureSuffix = "_Tex";

// dimension의 render target을 담는 텍스처 에셋의 타입이다. render target에 없는 차원이면 0이다.
TypeId RenderTargetStaticTextureType(TextureDimension dimension) noexcept;

// images로 새 텍스처 에셋을 만들어 저장한다(Docs/Design/RenderTargetTexture.ko.md 8.1절 — UE
// UTextureRenderTarget::ConstructTexture). path가 차 있으면 다음 빈 이름을 쓴다. 만든 에셋의 id를
// 준다. 되돌리기 한 번에 없어진다. 오류: 정수 형식 Unsupported, 이미지의 수나 크기가 맞지 않음
// InvalidArgument, EditorAssetSession::CreateAsset의 오류, 할당 실패.
//
// 사용 예:
//   auto made = CreateRenderTargetStaticTexture(allocator, session, "/Game/Maps/RT_Map_Tex",
//                                               images);
Result<AssetId> CreateRenderTargetStaticTexture(Allocator& allocator, EditorAssetSession& session,
                                                StringView path,
                                                const RenderTargetImages& images) noexcept;

} // namespace rocks::editor
