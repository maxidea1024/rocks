// 머티리얼이 텍스처를 어떤 사용자로 잡을지 정한다(WorldIntegration 내부, Docs/Design/
// TextureStreaming 5.8.1절).
#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

namespace rocks {

// desc의 텍스처 칸마다 사용자 종류를 out에 쓴다(크기는 desc.referencedTextureCount). 셰이더
// 하나라도 그 칸을 모든 mip이 있어야 옳은 방식으로 읽으면(MaterialTextureSlot::wholeResident)
// Full이고, 아니면 Streamed다. 런타임 가상 텍스처에 그리는 머티리얼은 셰이더가 읽는 칸이 모두
// Full이다. 한 번 그린 페이지는 mip이 더 올라와도 다시 그리지 않기 때문이다. 파라미터는
// desc.parameters의 값이다. 오류: 할당 실패(out은 비어 있다).
Result<void> BuildMaterialTextureUsers(const render::RenderMaterialDesc& desc,
                                       Array<TextureUserKind>& out) noexcept;

// 텍스처 파라미터 parameter를 읽는 slot 가운데 모든 mip이 필요한 것이 있으면 Full, 없으면
// Streamed다. 런타임 머티리얼이 그 파라미터에 넣은 텍스처를 잡을 때 쓴다.
TextureUserKind MaterialTextureParameterUser(const render::RenderMaterialDesc& desc,
                                             uint32 parameter) noexcept;

} // namespace rocks
