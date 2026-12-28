#pragma once

#include <Base/Types.h>

namespace rocks {

class RenderSceneCaches;
class RenderSceneConnection;
class TextureRenderCache;

// 장면에 로드·업로드가 남았는가다: 월드 컴포넌트가 기다리는 에셋, 메시 Loading·Uploading, 머티리얼
// Loading·WaitingTextures, 텍스처 Loading·Uploading, 다시 저장한 에셋의 준비 중인 새 판
// (RocksStrata 49장). Ready·Failed는 끝난 것이다. 장면 내용이 처음 다 준비된 프레임을 찾아
// 노출과 시간 이력을 새로 시작할 때 쓴다(Docs/Design/Renderer 51.4.1절 — Sandbox,
// Docs/Design/RocksStrata 37.16절 STD236 — 에디터 viewport).
//
// 텍스처의 큰 mip이 올라오는 중인지는 보지 않는다. 색의 선명함만 다르기 때문이다. 선명한 그림을
// 한 장 남기려면 RenderSceneConnection의 SettlingTextures도 본다.
//
// 사용 예(RenderSceneViewSource 함수 안 — 이번 프레임에 준비된 것이 이미 실린 뒤다):
//   const bool loading = SceneLoadsInFlight(*connection, *caches, *textures);
//
// 스레드: 캐시와 같은 스레드에서 부른다.
ROCKS_WORLDINTEGRATION_API bool SceneLoadsInFlight(const RenderSceneConnection& connection,
                                                   RenderSceneCaches& caches,
                                                   const TextureRenderCache& textures) noexcept;

// 같은 로드와 업로드의 남은 수다. 0이면 SceneLoadsInFlight가 거짓이다. 기다리는 쪽이 이 수가
// 바뀌는지로 로드가 나아가는지 본다. World component가 기다리는 에셋은 몇이든 하나로 센다.
ROCKS_WORLDINTEGRATION_API uint64 SceneLoadCount(const RenderSceneConnection& connection,
                                                 RenderSceneCaches& caches,
                                                 const TextureRenderCache& textures) noexcept;

} // namespace rocks
