#pragma once

namespace rocks {

class RenderSceneCaches;
class RenderSceneConnection;
class TextureRenderCache;

} // namespace rocks

namespace rocks::editor {

// viewport에 로드·업로드가 남았는가다(Docs/Design/RocksStrata 37장 37.13절 4·37.16절
// STD236): 월드 컴포넌트가 기다리는 에셋, 메시 Loading·Uploading, 머티리얼 Loading·WaitingTextures,
// 텍스처 Loading·Uploading. Ready·Failed는 끝난 것이다. 셸 background update의 유휴 대기
// (ShellSceneConnection::HasPendingWork)와 레벨 내용 준비 뒤 첫 프레임 cut
// (ShellSceneRendering)이 같은 셈을 쓴다.
//
// 사용 예:
//   const bool loading = SceneLoadsInFlight(*connection_, *caches_, *textures_);
//
// 셸 UI 스레드에서 부른다(캐시와 같은 스레드).
bool SceneLoadsInFlight(const RenderSceneConnection& connection, RenderSceneCaches& caches,
                        const TextureRenderCache& textures) noexcept;

} // namespace rocks::editor
