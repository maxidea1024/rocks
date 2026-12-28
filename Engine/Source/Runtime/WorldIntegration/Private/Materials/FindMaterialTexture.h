// 머티리얼이 그릴 텍스처를 찾는다(WorldIntegration 내부, Docs/Design/TextureStreaming 5.8.1절).
#pragma once

#include <WorldIntegration/Textures/TextureRenderInfo.h>

namespace rocks {

// 사용자 종류 user의 상태를 out에 쓴다. 모든 mip이 필요한 텍스처(Full)의 큰 mip을 읽지 못했으면
// 지금 있는 mip으로 그린다. 그리지 않는 것보다 흐린 것이 낫다. find는
// bool(TextureUserKind, TextureRenderInfo&)이고, 텍스처가 없으면 거짓이다. 오류의 까닭은 텍스처
// 캐시가 로그에 적는다.
//
// 사용 예:
//   const bool found = FindMaterialTexture(user, info, [&](TextureUserKind kind,
//                                                          TextureRenderInfo& out) noexcept {
//       return textures.Find(asset, out, kind);
//   });
template <class Finder>
bool FindMaterialTexture(TextureUserKind user, TextureRenderInfo& out, Finder find) noexcept {
    if (!find(user, out)) {
        return false;
    }

    TextureRenderInfo streamed;
    if (user == TextureUserKind::Full && out.state == TextureRenderState::Failed &&
        find(TextureUserKind::Streamed, streamed) && streamed.state != TextureRenderState::Failed) {
        out = streamed;
    }

    return true;
}

} // namespace rocks
