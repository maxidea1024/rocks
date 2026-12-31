#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <PlumeRender/PlumeRendererState.h>
#include <PlumeRender/PlumeResourceGroupRange.h>
#include <RenderData/MaterialEnums.h>
#include <RenderData/RenderParticles.h>
#include <World/Materials/SceneMaterialRef.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 렌더러 머티리얼의 참조 풀이·행 자원 묶음·매개변수 덮어쓰기다(Docs/Design/Plume/
// 10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.6절 PU6c4,
// Ribbon은 10.21-Pu7eRenderConnection.ko.md 10.21.4절 — UE GetUsedMaterials
// NiagaraSpriteRendererProperties.cpp:119–132, ProcessMaterialParameterBindings NR:490–600). 경고는
// 렌더러 종류 이름을 담는다({RendererKind}).
namespace rocks {

class PlumeRenderAssetLookup;
struct MaterialRenderInfo;
struct PlumeRendererMaterialSettings;
struct PlumeSystemRuntimeData;

// tick 직후 읽은 값으로 렌더러 상태마다 머티리얼·텍스처 에셋을 풀고 행 자원 묶음을 채운다(10.21.3절
// — 묶음 번호 = 렌더러 상태 번호 = PlumeRendererMaterialState::slot). groups는 상태마다 묶음 하나가
// materials·textures에서 차지하는 범위다(Sprite·Ribbon 묶음은 머티리얼 하나와 텍스처 항목 칸,
// Mesh·Light는 빈 범위 — Mesh 칸은 이어서 PlumeCollectMeshResources가 채운다). 항목마다
// textureAssets에 푼 텍스처를 둔다(덮어쓰기는 칸 번호가 아니라 이 에셋으로 장면 묶음에서 찾는다 —
// 값이 없으면 null). 머티리얼은 User 값이 머티리얼이면 그것, 아니면 렌더러 material이다. 공간이
// 어긋난 User 값·머티리얼이나 텍스처로 풀지 못한 객체는 렌더러(텍스처는 항목)마다 종류별 Warning 한
// 번이다(그 값은 쓰지 않는다). system은 경고에 쓰는 시스템 이름이다. 앞 내용을 지운다. 오류:
// OutOfMemory.
Result<void> PlumeCollectRendererMaterialResources(
    const PlumeSystemRuntimeData& data, const PlumeRenderAssetLookup& lookup, StringView system,
    Span<PlumeRendererState> states, Array<SceneMaterialRef>& materials, Array<AssetId>& textures,
    Array<PlumeResourceGroupRange>& groups) noexcept;

// 머티리얼 렌더 정보의 실효 blend를 out에 두고 참이다(첫 artifact의 셰이더 특성 — 장치 형식과
// 상관없는 값). desc가 없거나 특성을 읽지 못하면 거짓이다.
bool PlumeSpriteMaterialBlend(const MaterialRenderInfo& info, BlendMode& out) noexcept;

// 렌더러 상태 state(settings는 그 상태의 머티리얼 사본)의 묶음 하나 매개변수 덮어쓰기를 out 끝에
// 더한다. 차례는 UE와 같고(binding → scalar → vector →
// texture) 같은 매개변수가 또 나오면 나중 값이 앞 값을 바꾼다(매개변수마다 하나). 이름은 info desc
// 매개변수의 이름·종류로 찾고, revision이 바뀌면 다시 찾는다. 못 찾은 항목·유한하지 않은 값·
// 종류가 맞지 않는 텍스처는 그 항목만 빼고 렌더러·항목마다 Warning 한 번이다(PUD432). 텍스처는
// 행 텍스처 칸이 Ready일 때만 싣는다. lwcTile은 인스턴스 LWC tile(위치 binding을 월드로)이다.
// 오류: OutOfMemory.
Result<void>
PlumeAppendRendererMaterialOverrides(const PlumeRendererMaterialSettings& settings,
                                     PlumeRendererState& state, const MaterialRenderInfo& info,
                                     const Vec3& lwcTile, const RenderSceneSubsystem& scene,
                                     RenderPrimitiveId primitive, StringView system,
                                     Array<render::RenderParticleMaterialOverride>& out) noexcept;

} // namespace rocks
