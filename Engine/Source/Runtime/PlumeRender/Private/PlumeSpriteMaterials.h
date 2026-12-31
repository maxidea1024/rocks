#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <PlumeRender/PlumeRendererState.h>
#include <RenderData/MaterialEnums.h>
#include <RenderData/RenderParticles.h>
#include <World/Materials/SceneMaterialRef.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// Sprite 렌더러 머티리얼의 참조 풀이·행 자원 목록·매개변수 덮어쓰기다(Docs/Design/Plume/
// 10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.6절 PU6c4 — UE GetUsedMaterials
// NiagaraSpriteRendererProperties.cpp:119–132, ProcessMaterialParameterBindings NR:490–600).
namespace rocks {

class PlumeRenderAssetLookup;
struct MaterialRenderInfo;
struct PlumeRuntimeSpriteRenderer;
struct PlumeSystemRuntimeData;

// tick 직후 읽은 값으로 렌더러 상태마다 머티리얼·텍스처 에셋을 풀고 행 자원 목록을 채운다.
// materials는 렌더러 상태 차례(칸 번호 = PlumeRendererMaterialState::slot), textures는 상태 차례로
// 이어 붙인 텍스처 항목 칸이다(항목마다 textureSlots에 칸 번호, 값이 없으면 −1). 머티리얼은 User
// 값이 머티리얼이면 그것, 아니면 렌더러 material이다. 공간이 어긋난 User 값·머티리얼이나 텍스처로
// 풀지 못한 객체는 렌더러(텍스처는 항목)마다 종류별 Warning 한 번이다(그 값은 쓰지 않는다).
// system은 경고에 쓰는 시스템 이름이다. 앞 내용을 지운다. 실패하거나 장면이 목록을 받지 않으면
// PlumeRebaseSpriteMaterialTextures로 칸 번호를 장면의 옛 목록에 맞춘다. 오류: OutOfMemory.
Result<void> PlumeCollectRendererMaterialResources(const PlumeSystemRuntimeData& data,
                                                   const PlumeRenderAssetLookup& lookup,
                                                   StringView system,
                                                   Span<PlumeRendererState> states,
                                                   Array<SceneMaterialRef>& materials,
                                                   Array<AssetId>& textures) noexcept;

// 렌더러 상태마다 텍스처 항목 칸 번호를 sent(장면이 가진 행 텍스처 목록)에서 다시 찾는다. 항목이
// 푼 에셋이 sent에 없으면 −1이다(덮지 않음 — 다른 텍스처를 싣지 않는다).
void PlumeRebaseSpriteMaterialTextures(Span<PlumeRendererState> states,
                                       Span<const AssetId> sent) noexcept;

// 머티리얼 렌더 정보의 실효 blend를 out에 두고 참이다(첫 artifact의 셰이더 특성 — 장치 형식과
// 상관없는 값). desc가 없거나 특성을 읽지 못하면 거짓이다.
bool PlumeSpriteMaterialBlend(const MaterialRenderInfo& info, BlendMode& out) noexcept;

// 묶음 하나의 매개변수 덮어쓰기를 out 끝에 더한다. 차례는 UE와 같고(binding → scalar → vector →
// texture) 같은 매개변수가 또 나오면 나중 값이 앞 값을 바꾼다(매개변수마다 하나). 이름은 info desc
// 매개변수의 이름·종류로 찾고, revision이 바뀌면 다시 찾는다. 못 찾은 항목·유한하지 않은 값·
// 종류가 맞지 않는 텍스처는 그 항목만 빼고 렌더러·항목마다 Warning 한 번이다(PUD432). 텍스처는
// 행 텍스처 칸이 Ready일 때만 싣는다. lwcTile은 인스턴스 LWC tile(위치 binding을 월드로)이다.
// 오류: OutOfMemory.
Result<void>
PlumeAppendSpriteMaterialOverrides(const PlumeRuntimeSpriteRenderer& sprite,
                                   PlumeRendererState& state, const MaterialRenderInfo& info,
                                   const Vec3& lwcTile, const RenderSceneSubsystem& scene,
                                   RenderPrimitiveId primitive, StringView system,
                                   Array<render::RenderParticleMaterialOverride>& out) noexcept;

} // namespace rocks
