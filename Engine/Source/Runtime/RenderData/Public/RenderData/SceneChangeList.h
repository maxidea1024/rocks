#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderClothUpdate.h>
#include <RenderData/RenderCustomDepth.h>
#include <RenderData/RenderCustomPrimitiveDataUpdate.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderLightmapTexelMarks.h>
#include <RenderData/RenderOverlapLight.h>
#include <RenderData/RenderMaterialDesc.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/RenderOcclusionTest.h>
#include <RenderData/RenderParameterCollectionUpdate.h>
#include <RenderData/RenderDecalDesc.h>
#include <RenderData/RenderInstanceGroupUpdate.h>
#include <RenderData/RenderInstanceLods.h>
#include <RenderData/RenderInstanceMeshPrepare.h>
#include <RenderData/RenderPrimitiveVirtualTexture.h>
#include <RenderData/RenderShadowCacheBehavior.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderSparseVolumeTextureDesc.h>
#include <RenderData/RenderSplineMeshDesc.h>
#include <RenderData/RenderSplineMeshUpdate.h>
#include <RenderData/RenderLocalFogVolumeDesc.h>
#include <RenderData/RenderReflectionCaptureDesc.h>
#include <RenderData/RenderSkinBone.h>
#include <RenderData/RenderStaticLightingDesc.h>
#include <RenderData/RenderSubsurfaceProfileDesc.h>
#include <RenderData/RenderSpecularProfileDesc.h>
#include <RenderData/RenderToonProfileDesc.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/RenderVirtualTextureRequests.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <RenderData/RenderVolumeLightmapDesc.h>
#include <RenderData/TerrainEditorDisplay.h>

// 장면 변경 목록이다(Docs/Design/Renderer 22.2·22.3절, 23.4절, 4.2절). 게임 lane이 프레임마다
// 프레임 arena에 만들어 프레임 packet으로 넘긴다. 렌더러의 적용 순서는 멤버 순서와 같다: subsurface
// profile 추가 → profile 갱신 → 머티리얼 추가 → 머티리얼 갱신 → 메시 추가 → 인스턴스 제거 →
// 인스턴스 추가 → 변환 갱신 → 묶음 갱신 → 스플라인 메시 갱신 → custom primitive data 갱신 → 플래그
// 갱신 → 머티리얼 배정 → 메시 제거 → 머티리얼 제거 → profile 제거(23.4절 테이블·32.6.5절 — 같은
// packet에서 인스턴스를 지우거나 다른 머티리얼로 다시 묶은 뒤 옛 머티리얼을 지우고, 그 머티리얼이
// 놓은 profile을 지울 수 있다).
// 같은 목록 안 같은 id 명령은 목록 순서다. 머티리얼·메시는 장면이 아니라 렌더러 전역
// 테이블이다(장면 여럿이 같이 쓴다).
//
// 변환은 행 벡터 p·M(cm)이다(UE와 같다 — Renderer 1절).
namespace rocks::render {

// 인스턴스 종류다(종류마다 렌더러 처리기 — 4.2절). 값 2는 입자(Plume)의 몫이다.
enum class RenderInstanceKind : uint8 {
    StaticMesh = 0,
    // skinned 메시다(Docs/Design/Renderer 38.5a절 RS12a — 메시가 skin 메시여야 한다, pose는
    // skinPoses).
    SkinnedMesh = 1,
    // 입자 물체다(53.13절 FU13 — 메시와 section 머티리얼이 없고 localBounds를 호출자가 준다). 그릴
    // 것은 프레임마다 RendererFramePacket::particles의 묶음이 정한다.
    Particles = 2,
    // 정적 메시 하나를 여러 변환으로 그리는 묶음이다(Docs/Design/Renderer 55장). 장면 인스턴스
    // 하나가 묶음 하나이고, 자리마다의 값은 instanceGroupUpdates로 온다.
    InstancedStaticMesh = 3,
    // 정적 메시 하나를 곡선을 따라 휘어 그린다(Docs/Design/Renderer 56장). 곡선은
    // RenderInstanceDesc::splineMesh와 splineMeshUpdates로, 휜 상자는 localBounds로 온다.
    SplineMesh = 4
};

// 구운 라이트맵을 가질 수 있는 종류인가다. 인스턴스 묶음은 굽지 않는다.
constexpr bool CanHaveLightmap(RenderInstanceKind kind) noexcept {
    return kind == RenderInstanceKind::StaticMesh || kind == RenderInstanceKind::SplineMesh;
}

// 인스턴스 플래그 비트다.
enum RenderInstanceFlagBits : uint32 {
    // 그림자를 드리운다.
    RenderInstanceCastShadow = 1u << 0,
    // 움직일 수 있다(정적 조명 대상 아님).
    RenderInstanceMovable = 1u << 1,
    // 그린다(끄면 장면에 남고 그리지 않는다).
    RenderInstanceVisible = 1u << 2,
    // decal을 받지 않는다(UE bReceivesDecals 거짓 — 기본은 받는다, Renderer 30.5절 RS7d0). base
    // pass가 스텐실 수신 bit를 쓰지 않고 Forward+ base pass가 DBuffer를 읽지 않는다.
    RenderInstanceNoDecals = 1u << 3,
    // contact shadow를 드리우지 않는다(UE bCastContactShadow 거짓 — 기본은 그림자를 드리우면
    // contact shadow도 드리운다, Renderer 34.2절 RS10e1). GBuffer per-object 비트가 0이 된다.
    RenderInstanceNoContactShadow = 1u << 4,
    // 장면에서 뚫린 자리로 그린다(UE bHoldout — Renderer 46.5절 HO2). 렌더러가 primitive alpha
    // holdout을 지원하고 view가 알파를 전파하면 base pass가 장면 색 (0, 0, 0, 1)과 Unlit GBuffer를
    // 쓴다(출력 알파에서 투명). 깊이·velocity·그림자는 그대로다.
    RenderInstanceAlphaHoldout = 1u << 5,
    // 편집 선택이다(Renderer 49.5절 SP-RN2b — UE IsIndividuallySelected). 에디터 view가 선택
    // 외곽선(ViewDesc::editorSelectionColor)을 그린다.
    RenderInstanceEditorSelected = 1u << 6,
    // 하위 선택이다(UE IsParentSelected의 하위 선택색 — ViewDesc::editorSubduedSelectionColor).
    // Selected와 함께 켜지면 하위 선택색이다.
    RenderInstanceEditorSubdued = 1u << 7,
    // 볼륨 반투명 그림자 시전이다(Renderer 52.12절 TLV6c — UE bCastVolumetricTranslucentShadow ∧
    // CastShadow ∧ bCastDynamicShadow, PrimitiveSceneProxy.cpp:363). 반투명 그림자 켠 광원마다
    // 물체별 반투명 그림자(Fourier opacity)를 만들고 볼륨 조명 반투명 self-shadow·불투명 받기가
    // 읽는다.
    RenderInstanceCastVolumetricTranslucentShadow = 1u << 8,
    // 주 pass에 그리지 않는다(UE bRenderInMainPass 거짓 — Renderer 53.2절).
    // 깊이·velocity·base·하늘· 물·반투명·Wireframe 묶음에서 빠지고 그림자와 custom depth는 남는다.
    RenderInstanceNoMainPass = 1u << 9,
    // 반사 capture와 장면 sky light capture가 찍지 않는다(UE bVisibleInReflectionCaptures 거짓).
    RenderInstanceNoReflectionCapture = 1u << 10,
    // 실시간 sky light capture가 찍지 않는다(UE bVisibleInRealTimeSkyCaptures 거짓). 하늘
    // 머티리얼 section에만 뜻이 있다.
    RenderInstanceNoRealTimeSkyCapture = 1u << 11,
    // 그림자를 양면으로 드리운다(UE bCastShadowAsTwoSided — Renderer 53.3절). 그림자 묶음의 cull을
    // 끈다.
    RenderInstanceCastShadowTwoSided = 1u << 12,
    // directional 그림자를 물체별로 따로 만든다(UE bCastInsetShadow). cascade에서 빠지고 local
    // 그림자에는 남는다.
    RenderInstanceCastInsetShadow = 1u << 13,
    // 자기 그림자만 드리운다(UE bSelfShadowOnly). 장면 전체 그림자에서 모두 빠지고, 물체별 그림자를
    // 이 인스턴스만 받는다.
    RenderInstanceSelfShadowOnly = 1u << 14,
    // 거리장 장면에 넣지 않는다(UE bAffectDistanceFieldLighting 거짓 — Renderer 37.5b절).
    RenderInstanceNoDistanceField = 1u << 15,
    // 동적 간접 조명에 기여하지 않는다(UE bAffectDynamicIndirectLighting 거짓).
    RenderInstanceNoDynamicIndirect = 1u << 16,
    // 숨어도 간접 조명에 기여한다(UE bAffectIndirectLightingWhileHidden).
    RenderInstanceIndirectWhileHidden = 1u << 17,
    // 발광 표면이 광원 구실을 한다(UE bEmissiveLightSource). Radia가 작거나 먼 카드도
    // 남긴다(Renderer 37.5f절).
    RenderInstanceEmissiveLightSource = 1u << 18,
    // Polyte가 있는 메시도 대체 메시로 그린다(UE bDisallowNanite·bForceDisableNanite —
    // Docs/Design/Polyte 1.3절).
    RenderInstanceNoPolyte = 1u << 19,
    // render.polyte.allow_masked가 꺼져도 Masked 머티리얼을 Polyte로 그린다(UE
    // bForceNaniteForMasked).
    RenderInstancePolyteForceMasked = 1u << 20,
    // 편집 picking이 고르지 않는다(UE bSelectable 거짓 — Renderer 49.5절). hit proxy에서만 빠지고
    // 다른 pass와 선택 외곽선은 그대로다. 비트 21–25는 선택 외곽선 묶음
    // 번호(RenderInstanceEditorOutlineMask)다.
    RenderInstanceEditorUnpickable = 1u << 26,
    // 정적 조명을 쓰고 정적 그림자를 드리운다(UE HasStaticLighting ∧ CastsStaticShadow — 움직이지
    // 않는 정적 메시의 castShadow ∧ castStaticShadow, Renderer 30.6.6절 RS7e2c). 굽지 않은 그림자의
    // 미리 보기를 끈 게임이 본다.
    RenderInstanceCastsStaticShadow = 1u << 28,
    // 그림자가 구운 결과에 있다(RenderInstanceCastsStaticShadow이고, 쓰는 구운 결과에 유효한 항목이
    // 있다). Stationary 광원이 정적 caster로 본다.
    RenderInstanceBakedOccluder = 1u << 29,
    // 볼륨 라이트맵으로 그릴 때 채널 0인 directional 광원의 정적 그림자를 볼륨에서 한 점으로 읽는다
    // (UE bSingleSampleShadowFromStationaryLights — Renderer 30.6.10절 RS7e4c). 켜진 볼륨이 없거나
    // 라이트맵이 있으면 뜻이 없다.
    RenderInstanceSingleSampleStationaryShadow = 1u << 30
};

// 선택 외곽선 묶음 번호(Renderer 45.2.13절 TNR1e — UE GetStencilValue의 고유 id)가 플래그에서
// 놓이는 자리다. 번호가 같은 것끼리는 사이에 외곽선이 생기지 않는다. 번호는 0부터
// RenderInstanceEditorOutlineCount − 1까지이고 편집 선택 비트가 켜졌을 때만 뜻이 있다.
//
// 사용 예:
//   desc.flags |= RenderInstanceEditorSelected | (outline << RenderInstanceEditorOutlineShift);
inline constexpr uint32 RenderInstanceEditorOutlineShift = 21;
inline constexpr uint32 RenderInstanceEditorOutlineMask = 31u << RenderInstanceEditorOutlineShift;
inline constexpr uint32 RenderInstanceEditorOutlineCount = 28;
// Polyte로만 그리는 인스턴스다(지형의 Polyte 메시 — Docs/Design/Terrain 16.6절). section
// 머티리얼은 메시 셰이더 대신 Polyte 셰이더로 고른다. 이 인스턴스를 가리키는 지형
// component(TerrainRenderDesc::polyteInstance)가 있고 Polyte를 그리는 view에만 보인다. 거리장,
// Radia 카드, voxel, 물체별 그림자에는 들어가지 않는다.
inline constexpr uint32 RenderInstancePolyteOnly = 1u << 27;
// 광선 추적 장면에 넣지 않는다(UE bVisibleInRayTracing 거짓 — Docs/Design/RayScene 4.11절). 비트
// 28–30은 라이트맵이 쓴다(Docs/Design/Ignis).
inline constexpr uint32 RenderInstanceNoRayTracing = 1u << 31;
// 편집 선택이 쓰는 비트 전체다(TerrainRenderDesc::editorFlags가 받는 비트이기도 하다).
inline constexpr uint32 RenderInstanceEditorSelectionMask =
    RenderInstanceEditorSelected | RenderInstanceEditorSubdued | RenderInstanceEditorOutlineMask;
static_assert((RenderInstanceEditorOutlineMask &
               (RenderInstanceEditorSelected | RenderInstanceEditorSubdued |
                RenderInstancePolyteForceMasked | RenderInstanceEditorUnpickable)) == 0,
              "The selection outline number must not share bits with the instance flags");

// 인스턴스 섹션 하나의 상태 bit다(Renderer 49.10절 SP-RN2d — 메시 편집기의 섹션 격리·강조).
// 섹션마다 byte 하나로 주고, 상태가 없으면 목록을 비운다.
enum RenderSectionStateFlag : uint8 {
    // 이 섹션을 어떤 pass도 그리지 않는다(그림자·hit proxy 포함 — UE SectionIndexPreview·
    // MaterialIndexPreview가 거르는 섹션).
    RenderSectionHidden = 1u << 0,
    // 선택 외곽선에서 뺀다(UE SelectedEditorSection·SelectedEditorMaterial이 아닌 섹션). 고르기는
    // 그대로 된다.
    RenderSectionNotOutlined = 1u << 1
};
inline constexpr uint8 RenderSectionStateMask = RenderSectionHidden | RenderSectionNotOutlined;

struct RenderInstanceDesc {
    RenderInstanceKind kind = RenderInstanceKind::StaticMesh;
    // Particles는 비운다.
    RenderMeshId mesh;
    Mat4d localToWorld;
    // Particles와 SplineMesh 행의 local bounds(cm)다. 다른 행은 메시 bounds를 쓰므로 읽지 않는다.
    RenderLocalBounds localBounds;
    // SplineMesh 행의 곡선이다. 다른 행은 읽지 않는다.
    RenderSplineMeshDesc splineMesh;
    // actor world 위치(cm — UE ActorWorldPosition)다.
    Vec3d actorWorldPosition;
    uint32 flags = RenderInstanceVisible;
    // 최대 그리기 거리(cm — bounds 원점과 카메라 거리, 0 = 무한)다.
    double maxDrawDistance = 0.0;
    // 최소 그리기 거리(cm — 이보다 가까우면 그리지 않는다, 0 = 없음)다.
    double minDrawDistance = 0.0;
    // 머티리얼의 WPO를 계산하는가다(UE bEvaluateWorldPositionOffset — Renderer 53.5절 FU5).
    // 거짓이면 정점이 움직이지 않는다. 머티리얼이 "늘 평가"를 켰으면 이 값과 끄기 거리를 무시한다.
    bool evaluateWorldPositionOffset = true;
    // 카메라에서 bounds 중심까지 이 거리(cm) 이상이면 WPO를 끈다(UE
    // WorldPositionOffsetDisableDistance, 0 = 없음). 렌더러의 render.view_distance_scale을 곱한다.
    double worldPositionOffsetDisableDistance = 0.0;
    // 투명 정렬의 우선순위다(UE TranslucencySortPriority — 거리보다 먼저 보고, 큰 값이 나중에
    // 그려져 앞에 온다).
    int32 translucencySortPriority = 0;
    // 투명 정렬 거리에 더하는 값(cm — UE TranslucencySortDistanceOffset)이다. 클수록 먼저 그린다.
    float translucencySortDistanceOffset = 0.0f;
    // 켜진 WPO가 있으면 서 있어도 velocity를 쓰는가다(UE bWorldPositionOffsetWritesVelocity).
    // 거짓이면 물체가 움직인 프레임에만 쓴다.
    bool worldPositionOffsetWritesVelocity = true;
    // 모든 section의 뒷면도 그린다(UE FMeshBatch::bDisableBackfaceCulling — Renderer 53.3절). 양면
    // 머티리얼과 달리 뒷면의 법선을 뒤집지 않는다. 입자에는 뜻이 없다. 바꾸려면 인스턴스를 다시
    // 추가한다.
    bool drawBackFaces = false;
    // 편집 보기 모드 Wireframe 색(sRGB 8bit — Renderer 42.5c절 RN6c, UE 프록시 WireframeColor)이다.
    // 기본은 흰색(UE 프록시 기본)이고 호스트가 UE 규칙(mobility·재정의)으로 채운다. 바꾸려면
    // 인스턴스를 다시 추가한다(UE 프록시 재생성과 같다).
    Color wireframeColor = Color(255, 255, 255, 255);
    // custom depth(Renderer 51.9.5절 PP6b)다. 바꾸려면 인스턴스를 다시 추가한다.
    RenderCustomDepthDesc customDepth;
    // 가려졌을 때 그리기를 건너뛰는 방식(Renderer 27.10절)이다. 바꾸려면 인스턴스를 다시 추가한다.
    RenderOcclusionTest occlusionTest = RenderOcclusionTest::Automatic;
    // 무엇이 달라졌을 때 가상 그림자를 다시 그리는가다(Docs/Design/VirtualShadows 13.3절). 입자는
    // 늘 달라지므로 읽지 않는다. 바꾸려면 인스턴스를 다시 추가한다.
    RenderShadowCacheBehavior shadowCacheBehavior = RenderShadowCacheBehavior::Auto;
    // 런타임 가상 텍스처에 그리기와 주 pass에서 빼기다(Docs/Design/VirtualTexture 8장). 바꾸려면
    // 인스턴스를 다시 추가한다.
    RenderPrimitiveVirtualTextureDesc virtualTexture;
    // 이 거리(cm) 안의 자기 표면은 거리장 그림자를 드리우지 않는다(UE DistanceFieldSelfShadowBias
    // — Renderer 37.5i절, 0 이상). 바꾸려면 인스턴스를 다시 추가한다.
    float distanceFieldSelfShadowBias = 0.0f;
    // 구운 정적 조명(Renderer 30.6.3절 RS7e1)이다. CanHaveLightmap이 참인 종류만 가질 수 있다.
    // 바꾸려면 인스턴스를 다시 추가한다.
    RenderStaticLightingDesc staticLighting;
    // 굽지 않은 물체의 라이트맵 해상도(Ignis 14.19.3절 — 밀도 보기)다. staticLighting에 atlas가
    // 있으면 읽지 않는다. 바꾸려면 인스턴스를 다시 추가한다.
    RenderUnbuiltLightmapDesc unbuiltLightmap;
    // section 순 머티리얼이다(UE GetMaterial(sectionIndex) — 메시 section은 slot 번호를 갖지
    // 않는다). 수가 메시 section 수와 같아야 한다(다르면 계약 위반 — 그 추가를 거부). null은
    // 머티리얼 없음이다. 장면이 복사한다(packet arena 수명). Particles는 비운다.
    Span<const RenderMaterialId> sectionMaterials;
    // section 순 상태(RenderSectionStateFlag bit)다. 비면 상태 없음이고, 아니면 수가 메시 section
    // 수와 같아야 한다(다르거나 모르는 bit면 계약 위반 — 그 추가를 거부). 추가와 함께 주면 첫
    // 프레임부터 숨은 섹션이 비치지 않는다. 장면이 복사한다(packet arena 수명).
    Span<const uint8> sectionStates;
    // section 순 Polyte 대체 머티리얼이다(UE Nanite Override Material — Docs/Design/Polyte 12장).
    // Polyte로 그릴 때만 sectionMaterials 대신 쓴다. 비면 대체가 없다. 아니면 수가 메시 section
    // 수와 같아야 하고(다르면 그 추가를 거부), null인 칸은 sectionMaterials의 것을 쓴다.
    // Particles와 RenderInstancePolyteOnly는 비운다. 장면이 복사한다(packet arena 수명).
    //
    // 사용 예: 첫 section만 Polyte에서 다른 머티리얼로 그린다.
    //   const RenderMaterialId polyteMaterials[] = {maskedLeaf, {}};
    //   desc.polyteSectionMaterials = polyteMaterials;
    Span<const RenderMaterialId> polyteSectionMaterials;
    // 머티리얼이 번호로 읽는 물체의 값(custom primitive data — 58.2절)이다. 비유한 값은 0이 되고
    // RenderMaxCustomPrimitiveData개 뒤는 버린다. 바꾸려면
    // SceneChangeList::customPrimitiveDataUpdates를 쓴다. 장면이 복사한다(packet arena 수명).
    Span<const float> customPrimitiveData;
};

struct RenderMeshAdd {
    RenderMeshId id;
    RenderMeshDesc desc;
};

struct RenderInstanceAdd {
    RenderInstanceId id;
    RenderInstanceDesc desc;
};

// skinned 인스턴스 pose 갱신이다(Docs/Design/Renderer 38.5a절 RS12a). bones는 메시 bone map 순이고
// 수가 메시 boneCount와 같아야 한다(다르면 그 갱신을 거부 — Error). teleport면 이전 pose도 이
// 값이다 (velocity 0). 장면이 복사한다(packet arena 수명).
// morphWeights는 메시 morph 수와 같은 수다(morph 없는 메시는 비움 — 38.5c절 RS12c, 다르거나
// 유한하지 않으면 그 갱신을 거부). 음수·1 넘는 값도 그대로 쓴다(UE와 같다).
//
// previousBones와 previousMorphWeights는 메시를 바꾼 프레임(meshUpdates)의 첫 pose에만 준다. 지난
// 프레임의 pose를 새 메시의 본 배치와 morph 수로 다시 구한 값이다. 그 프레임에도 본 움직임이
// velocity에 남는다. 둘 다 비우면 이전 = 현재다. 다른 때에 주거나, 수가 다르거나, 유한하지 않거나,
// teleport와 함께 주면 그 갱신을 거부한다.
struct RenderSkinPose {
    RenderInstanceId id;
    Span<const RenderSkinBone> bones;
    bool teleport = false;
    Span<const float> morphWeights;
    Span<const RenderSkinBone> previousBones = {};
    Span<const float> previousMorphWeights = {};
};

// 인스턴스를 유지한 채 그리는 메시를 바꾼다(Docs/Design/Renderer 53.14절). 같은 물체의 LOD를 바꿀
// 때 쓴다. 빼고 다시 넣는 것과 달리 이전 변환과 GPU 행 같은 물체의 상태가 끊기지 않는다. 다른
// 물체로 바뀌는 것이면 removes와 adds를 쓴다.
//
// 새 메시는 같은 packet의 meshAdds로 올려도 되고, 옛 메시는 같은 packet의 meshRemoves로 지워도
// 된다. skinned 인스턴스의 pose와 천 결과는 비운다. 같은 packet의 skinPoses와 clothUpdates로 새
// 메시의 값을 준다.
//
// 오류: 메시나 머티리얼이 살아 있지 않거나, 종류·섹션 수·라이트맵 값이 새 메시와 맞지 않으면
// Error를 남기고 그 인스턴스를 뺀다. 추가가 거부된 것과 같다. 옛 메시가 곧 지워질 수 있어 남기지
// 않는다.
//
// 사용 예:
//   const RenderInstanceMeshUpdate update{id, lodMesh, materials, {}, flags};
//   changes.meshUpdates = Span<const RenderInstanceMeshUpdate>(&update, 1);
struct RenderInstanceMeshUpdate {
    RenderInstanceId id;
    RenderMeshId mesh;
    // section 순서의 머티리얼과 상태다. 규칙은 RenderInstanceDesc와 같다.
    Span<const RenderMaterialId> sectionMaterials;
    Span<const uint8> sectionStates;
    // 새 RenderInstanceFlagBits다. 구운 조명을 따르는 비트가 LOD마다 다르므로 함께 바꾼다.
    uint32 flags = RenderInstanceVisible;
    // 구운 조명은 LOD마다 다르다. 규칙은 RenderInstanceDesc와 같다.
    RenderStaticLightingDesc staticLighting;
    RenderUnbuiltLightmapDesc unbuiltLightmap;
    // 새 메시의 Polyte 대체 머티리얼이다. 규칙은 RenderInstanceDesc와 같고, 비면 앞의 대체를
    // 없앤다.
    Span<const RenderMaterialId> polyteSectionMaterials = {};
};

// 간접 조명이 표면을 읽을 때 그릴 메시다(Docs/Design/Renderer 53.14.7절). Radia 카드 캡처와
// VoxelConeTracing의 voxel화가 그리는 메시 대신 이것을 그린다. 그래서 그리는 LOD가 바뀌어도 카드를
// 다시 찍지 않는다. 메시 교체 뒤에도 남고, 인스턴스를 빼면 없어진다.
//
// mesh가 null이면 그리는 메시로 돌아간다. 그리는 메시가 Polyte이면 쓰지 않는다. section은 이 메시의
// 것이고 규칙은 RenderInstanceDesc와 같다. materialAssignments와 sectionStateUpdates는 그리는
// 메시만 고치므로, 머티리얼이나 숨긴 section이 바뀌면 이것도 다시 보낸다.
//
// 오류: 살아 있지 않은 인스턴스나 메시, 입자와 skinned 인스턴스, 본이 있는 메시, 맞지 않는 section
// 목록이면 Error를 남기고 이 갱신만 버린다(앞의 간접 메시가 남는다).
//
// 사용 예:
//   const RenderInstanceIndirectMesh indirect{id, coarseMesh, materials, {}};
//   changes.indirectMeshes = Span<const RenderInstanceIndirectMesh>(&indirect, 1);
struct RenderInstanceIndirectMesh {
    RenderInstanceId id;
    RenderMeshId mesh;
    Span<const RenderMaterialId> sectionMaterials;
    Span<const uint8> sectionStates;
};

// 변환 갱신이다. teleport면 이전 변환을 새 값으로 리셋한다(velocity 0 — 4.2절).
struct RenderInstanceTransform {
    RenderInstanceId id;
    Mat4d localToWorld;
    Vec3d actorWorldPosition;
    bool teleport = false;
};

// local bounds 갱신이다. Particles 행(Renderer 53.13절 — 효과 bounds는 프레임마다 바뀐다)과 정점이
// 바뀌는 메시(RenderMeshDesc::hasDynamicVertices)의 행만 받는다. 메시 행은 정점이 바뀌었다는 뜻이라
// bounds가 같아도 그림자 캐시를 다시 그린다.
struct RenderInstanceBoundsUpdate {
    RenderInstanceId id;
    RenderLocalBounds localBounds;
};

struct RenderInstanceFlagsUpdate {
    RenderInstanceId id;
    uint32 flags = 0;
};

// 섹션 상태 갱신이다(Renderer 49.10절 SP-RN2d). states 규칙은 RenderInstanceDesc::sectionStates와
// 같고(비면 상태를 지운다), 어기면 그 갱신만 버린다(Error).
struct RenderInstanceSectionStates {
    RenderInstanceId id;
    Span<const uint8> states;
};

struct SceneChangeList {
    // subsurface profile 추가·갱신(렌더러 전역 테이블 — Docs/Design/Renderer 32.6.5절)이다.
    // 머티리얼 추가·갱신 앞이라 머티리얼이 같은 packet의 새 profile을 가리킬 수 있다.
    Span<const RenderSubsurfaceProfileAdd> subsurfaceProfileAdds;
    Span<const RenderSubsurfaceProfileUpdate> subsurfaceProfileUpdates;
    // toon profile 추가·갱신이다(Docs/Design/ToonShading 5절 — 순서 규칙은 subsurface profile과
    // 같다).
    Span<const RenderToonProfileAdd> toonProfileAdds;
    Span<const RenderToonProfileUpdate> toonProfileUpdates;
    // specular profile 추가·갱신이다(Docs/Design/LayeredSurface 12.3절 — 순서 규칙은 같다).
    Span<const RenderSpecularProfileAdd> specularProfileAdds;
    Span<const RenderSpecularProfileUpdate> specularProfileUpdates;
    // sparse volume texture 추가(렌더러 전역 표 — Docs/Design/Renderer 48.8절 2)다. 머티리얼
    // 추가 앞이라 머티리얼이 같은 packet의 새 SVT를 가리킬 수 있다. 값 교체는 없다(제거 + 추가).
    Span<const RenderSparseVolumeTextureAdd> sparseVolumeTextureAdds;
    Span<const RenderMaterialAdd> materialAdds;
    // 살아 있는 머티리얼의 기술 전체를 새 것으로 바꾼다(Docs/Design/Renderer 23.4절 — 에디터에서
    // 다시 쿠킹한 머티리얼). id와 그것을 쓰는 쪽은 그대로고 artifact·칸 수가 달라도 된다. 옛 기술이
    // 빌린 데이터는 이 packet을 적용하고 그 프레임 GPU가 끝날 때까지 산다. 추가 다음, 갱신 앞에
    // 적용한다.
    Span<const RenderMaterialAdd> materialReplaces;
    Span<const RenderMaterialUpdate> materialUpdates;
    // 라이트맵 atlas 추가(렌더러 전역 테이블 — Docs/Design/Renderer 30.6.3절)다. 인스턴스 추가
    // 앞이라 인스턴스가 같은 packet의 새 atlas를 가리킬 수 있다.
    Span<const RenderLightmapAtlasAdd> lightmapAtlasAdds;
    // 살아 있는 atlas의 텍스처를 새 것으로 바꾼다(에디터에서 다시 쿠킹한 텍스처). id와 쓰는
    // 인스턴스는 그대로고, 품질은 바꿀 수 없다. 추가 다음에 적용한다.
    Span<const RenderLightmapAtlasAdd> lightmapAtlasReplaces;
    Span<const RenderMeshAdd> meshAdds;
    // 장면의 볼륨 라이트맵(Docs/Design/Renderer 30.6.10절 RS7e4)이다. 인스턴스 변경 앞에서 조각
    // 제거 → 바탕 제거 → 바탕 추가 → 조각 추가 → 켜기 순으로 적용한다. 그래서 한 packet에서
    // 바탕을 바꿀 수 있다.
    Span<const RenderVolumeLightmapId> volumeLightmapRemoves;
    Span<const RenderVolumeLightmapAdd> volumeLightmapAdds;
    Span<const RenderVolumeLightmapUse> volumeLightmapUses;
    Span<const RenderInstanceId> removes;
    Span<const RenderInstanceAdd> adds;
    // 추가 뒤, 변환 앞에 적용한다. 뒤의 갱신은 모두 새 메시에 견준다.
    Span<const RenderInstanceMeshUpdate> meshUpdates;
    // 메시 교체 뒤에 적용한다. 경로 추적은 읽지 않으므로 누적이 이어진다.
    Span<const RenderInstanceIndirectMesh> indirectMeshes;
    Span<const RenderInstanceTransform> transforms;
    // 인스턴스 묶음 갱신(55.2절 — 인스턴스 추가와 변환 뒤에 적용)이다. 추가한 packet에 갱신이
    // 없으면 자리가 0개인 묶음이다.
    Span<const RenderInstanceGroupUpdate> instanceGroupUpdates;
    // 스플라인 메시의 곡선과 휜 상자다(56.2절 — 추가와 변환 뒤에 적용한다).
    Span<const RenderSplineMeshUpdate> splineMeshUpdates;
    // 물체의 custom primitive data다(58.2절 — 추가와 변환 뒤에 적용한다).
    Span<const RenderCustomPrimitiveDataUpdate> customPrimitiveDataUpdates;
    // 이 장면의 파라미터 컬렉션 값이다(MaterialSystem 9.9절). 다른 목록과 순서가 없다.
    Span<const RenderParameterCollectionUpdate> parameterCollectionUpdates;
    // 변환과 같은 단계에 적용한다(추가 뒤).
    Span<const RenderInstanceBoundsUpdate> boundsUpdates;
    Span<const RenderInstanceFlagsUpdate> flagUpdates;
    // 섹션 상태(49.10절 SP-RN2d — 플래그 갱신 다음, 머티리얼 배정 앞에 적용)다.
    Span<const RenderInstanceSectionStates> sectionStateUpdates;
    // 렌더러가 고를 LOD의 목록(55.6절, VirtualTexture 6.2.1절 — 섹션 상태 다음, 머티리얼 배정 앞에
    // 적용)이다. 추가한 packet에 없으면 인스턴스의 메시로 그린다.
    Span<const RenderInstanceLods> instanceLods;
    // skinned 인스턴스 pose(38.5a절 RS12a — 인스턴스 추가·변환 뒤에 적용)다.
    Span<const RenderSkinPose> skinPoses;
    // skinned 인스턴스 천 결과(38.5e절 RS12e — pose 다음에 적용)다.
    Span<const RenderClothUpdate> clothUpdates;
    Span<const RenderMaterialAssignment> materialAssignments;
    // 메시를 바꾸기 전에 광선 장면을 준비하는 요청이다(53.14.8절). 머티리얼 배정 뒤에 받는다. 끝난
    // 요청의 메시와 머티리얼은 같은 packet에서 지울 수 있다.
    Span<const RenderInstanceMeshPrepare> meshPrepares;
    Span<const RenderMeshId> meshRemoves;
    // 라이트맵 atlas 제거다(인스턴스 제거 뒤).
    Span<const RenderLightmapAtlasId> lightmapAtlasRemoves;
    Span<const RenderMaterialId> materialRemoves;
    // subsurface profile 제거다. 머티리얼 제거 뒤라 지운 머티리얼이 놓은 profile을 지울 수 있다.
    Span<const RenderSubsurfaceProfileId> subsurfaceProfileRemoves;
    Span<const RenderToonProfileId> toonProfileRemoves;
    Span<const RenderSpecularProfileId> specularProfileRemoves;
    // sparse volume texture 제거다(머티리얼 제거 뒤).
    Span<const RenderSparseVolumeTextureId> sparseVolumeTextureRemoves;
    // sparse volume texture 스트리밍 요청이다(48.9절 2 — SVT 추가 뒤 렌더러 전역 스트리밍 관리자에
    // 넣는다, 없는 id는 무시).
    Span<const RenderSparseVolumeTextureRequest> sparseVolumeTextureRequests;
    // 광원(Docs/Design/Renderer 24.2절 — 인스턴스 다음에 제거 → 추가 → 값 교체 → 변환 순으로
    // 적용)이다.
    Span<const RenderLightId> lightRemoves;
    Span<const RenderLightAdd> lightAdds;
    Span<const RenderLightUpdate> lightUpdates;
    Span<const RenderLightTransform> lightTransforms;
    // 반사 capture(Docs/Design/Renderer 30.3절 RS7b — 광원 다음에 제거 → 추가 → 값 교체 → 다시
    // 찍기 요청(53.9절) 순으로 적용)다.
    Span<const RenderReflectionCaptureId> reflectionCaptureRemoves;
    Span<const RenderReflectionCaptureAdd> reflectionCaptureAdds;
    Span<const RenderReflectionCaptureUpdate> reflectionCaptureUpdates;
    Span<const RenderReflectionCaptureRefresh> reflectionCaptureRefreshes;
    // decal(Docs/Design/Renderer 30.5절 RS7d — 반사 capture 다음에 제거 → 추가 → 값 교체 순으로
    // 적용)이다.
    Span<const RenderDecalId> decalRemoves;
    Span<const RenderDecalAdd> decalAdds;
    Span<const RenderDecalUpdate> decalUpdates;
    // 지역 안개 볼륨(Docs/Design/Renderer 40.5e절 LFV1 — decal 다음에 제거 → 추가 → 값 교체 순으로
    // 적용)이다.
    Span<const RenderLocalFogVolumeId> localFogVolumeRemoves;
    Span<const RenderLocalFogVolumeAdd> localFogVolumeAdds;
    Span<const RenderLocalFogVolumeUpdate> localFogVolumeUpdates;
    // 이종 볼륨(Docs/Design/Renderer 47.5a절 HV1 — 지역 안개 볼륨 다음에 제거 → 추가 → 값 교체
    // 순으로 적용, 변환도 값 교체로 온다)이다.
    Span<const RenderHeterogeneousVolumeId> heterogeneousVolumeRemoves;
    Span<const RenderHeterogeneousVolumeAdd> heterogeneousVolumeAdds;
    Span<const RenderHeterogeneousVolumeUpdate> heterogeneousVolumeUpdates;
    // 가상 텍스처 볼륨이다(Docs/Design/VirtualTexture 5.3절 — 제거 → 추가 → 값 교체 순).
    Span<const RenderVirtualTextureVolumeId> virtualTextureVolumeRemoves;
    Span<const RenderVirtualTextureVolumeAdd> virtualTextureVolumeAdds;
    Span<const RenderVirtualTextureVolumeUpdate> virtualTextureVolumeUpdates;
    // 게임이 부른 다시 그리기와 미리 부르기다. 볼륨의 값 교체 다음에 적용한다(8.3–8.4절).
    Span<const RenderVirtualTextureInvalidate> virtualTextureInvalidates;
    Span<const RenderVirtualTexturePreload> virtualTexturePreloads;
    // 지형 component(Docs/Design/Renderer 45.2.2절 TNR1 — 지역 안개 볼륨 다음, 머티리얼 제거 앞에
    // 제거 → 추가 → 값 교체 순으로 적용 — 같은 packet의 머티리얼 추가를 가리킬 수 있다)다.
    Span<const RenderTerrainId> terrainRemoves;
    Span<const RenderTerrainAdd> terrainAdds;
    Span<const RenderTerrainUpdate> terrainUpdates;
    // 지형 component의 편집 선택 표시만 바꾼다(값 교체 다음에 적용한다). 행 revision이 오르지 않아
    // 그림자 캐시가 그대로다(Docs/Design/Renderer 45.2.13절).
    Span<const RenderTerrainEditorFlagsUpdate> terrainEditorFlagUpdates;
    // 지형 component의 custom primitive data만 바꾼다(값 교체 다음에 적용한다). 행 revision은
    // 오르지 않는다. 깊이가 머티리얼을 읽는 지형만 그림자를 다시 그린다(Renderer 58.6절).
    Span<const RenderTerrainCustomPrimitiveDataUpdate> terrainCustomPrimitiveDataUpdates;
    // 지형 component를 대신 그리는 Polyte 메시만 바꾼다(값 교체 다음에 적용한다). 행 revision은
    // 오르지 않는다: 무엇으로 그리는지가 바뀌면 그림자의 정적 caster 목록이 바뀐다(지형 16.6절).
    Span<const RenderTerrainPolyteUpdate> terrainPolyteUpdates;
    // 지형 component의 편집 표시를 바꾼다(지형 명령의 마지막). editor view에만 보이고 행 revision은
    // 오르지 않는다(Docs/Design/Renderer 45.2.14절).
    Span<const RenderTerrainEditorDisplayUpdate> terrainEditorDisplayUpdates;
    // 참이면 skyLight로 장면 sky light 값을 바꾼다(present 거짓이면 없앰).
    bool skyLightChanged = false;
    RenderSkyLightDesc skyLight;
    // 참이면 fog로 장면 height fog 값을 바꾼다(present 거짓이면 없앰 — 28.2절).
    bool fogChanged = false;
    RenderHeightFogDesc fog;
    // 참이면 skyAtmosphere로 장면 대기 값을 바꾼다(present 거짓이면 없앰 — 28.5절).
    bool skyAtmosphereChanged = false;
    RenderSkyAtmosphereDesc skyAtmosphere;
    // 참이면 volumetricCloud로 장면 볼륨 구름 값을 바꾼다(present 거짓이면 없앰 — 44.5a절 VC1).
    bool volumetricCloudChanged = false;
    RenderVolumetricCloudDesc volumetricCloud;
    // 참이면 보기 모드 Stationary Light Overlap이 세는 광원 목록을 통째로 바꾼다(Docs/Design/Ignis
    // 14.19.4절). hasStationaryLightOverlap이 거짓이면 목록이 "없음"이 된다(광원 0개와 다르다).
    bool stationaryLightOverlapChanged = false;
    bool hasStationaryLightOverlap = false;
    Span<const RenderOverlapLight> stationaryLightOverlap;
    // 참이면 보기 모드 LightmapTexels가 보이는 texel 상태를 통째로 바꾼다(Docs/Design/Ignis
    // 14.19.6절). 목록에 없는 atlas는 "모름"이다.
    bool lightmapTexelMarksChanged = false;
    Span<const RenderLightmapTexelMarks> lightmapTexelMarks;
    // 게임 lane이 아직 보내지 않은 적재 중 항목 수다 — 메시·머티리얼 에셋을 기다리는 인스턴스와
    // 텍스처를 기다리는 지정 cube(sky light·반사 capture)다(Renderer 30.3절 RS7b4·RS7b5a — 0보다
    // 크면 장면이 적재 중이라 렌더러가 반사 capture를 미룬다). packet마다 지금 값을 보낸다.
    uint32 pendingLoads = 0;
    // 로드는 끝났지만 새로 쓰기 시작한 텍스처의 큰 mip이 아직 올라오는 중이다(Docs/Design/
    // TextureStreaming 5.7.7절). 참이면 렌더러가 아직 보인 적이 없는 반사 capture와 sky
    // 장면 capture를 미룬다. 보이던 것은 그대로 다시 찍는다. packet마다 지금 값을 보내고, 기다리는
    // 상한은 게임 lane이 센다.
    bool texturesSettling = false;
    // 엔진 기본 머티리얼이다(Docs/Design/Renderer 21.4·23.6절 — 머티리얼 없음·Skip section을
    // 그린다). null이면 그대로다. 같은 packet의 머티리얼 추가 뒤에 받으며, 렌더러가 붙잡아 지워지지
    // 않는다. 게임 lane은 엔진 시작 gate에서 로드를 끝낸 뒤 첫 packet에 보낸다.
    RenderMaterialId engineDefaultMaterial;
    // 참이면 렌더러가 붙잡은 엔진 기본 머티리얼을 놓는다(같은 packet의 머티리얼 제거 바로 앞).
    // 렌더러는 계속 도는데 머티리얼 데이터를 빌려준 연결이 먼저 사라질 때 쓴다(에디터 셸 종료 —
    // Docs/Design/RocksStrata 37.13절 5). 모든 장면이 빠진 뒤에만 보낸다.
    bool releaseEngineDefaultMaterial = false;
};

// 변경 목록에 렌더러가 장면을 바꿀 항목이 있는가다. 렌더러 PathTracing 장면 무효화(Docs/Design/
// Renderer 35.2절 RS11b — UE InvalidatePathTracedOutput을 부르는 변경들)와 Realtime이 꺼진 에디터
// viewport의 다시 그리기 판정(Docs/Design/RocksStrata 37.13절 4)이 같이 쓴다. 목록·바뀜 표시·기본
// 머티리얼을 본다. pendingLoads와 texturesSettling은 packet마다 싣는 지금 값이라 보지 않는다
// (texturesSettling이 거짓이 된 것은 RenderSceneSubsystem::TakeTextureWaitEnded가 알린다). 천
// 갱신(clothUpdates)은 매 packet 오므로 목록 유무로 보지 않는다(값이 바뀐 갱신은 렌더러가
// RenderScene::ClothChangeFrame으로 따로 본다 — 38.5e절 RS12e). sparse volume texture 스트리밍
// 요청(sparseVolumeTextureRequests)도 소비자가 프레임마다 다시 싣는 지금 값이라 보지 않는다(48.9절
// 2 — 재생 프레임 바뀜은 이종 볼륨 값 교체로 온다). 가상 텍스처를 미리 부르는
// 요청(virtualTexturePreloads)은 그림을 바꾸지 않아 보지 않는다. SceneChangeList에 칸을 더하면
// 여기에도 더한다.
//
// 사용 예(받아들여진 packet마다):
//   if (HasSceneChanges(packet.changes)) { views.NotifySceneChanged(packet.scene); }
//
// 준비 요청(meshPrepares)은 그림을 바꾸지 않지만, 그리는 프레임이 있어야 준비가 나아가므로 본다.
//
// HasDrawnSceneChanges는 간접 메시와 준비 요청을 뺀 것이다. 둘을 읽지 않는 그림(경로 추적의 누적)이
// 본다.
inline bool HasDrawnSceneChanges(const SceneChangeList& changes) noexcept {
    const bool lists =
        !changes.subsurfaceProfileAdds.IsEmpty() || !changes.subsurfaceProfileUpdates.IsEmpty() ||
        !changes.toonProfileAdds.IsEmpty() || !changes.toonProfileUpdates.IsEmpty() ||
        !changes.toonProfileRemoves.IsEmpty() || !changes.specularProfileAdds.IsEmpty() ||
        !changes.specularProfileUpdates.IsEmpty() || !changes.specularProfileRemoves.IsEmpty() ||
        !changes.materialAdds.IsEmpty() || !changes.materialReplaces.IsEmpty() ||
        !changes.materialUpdates.IsEmpty() || !changes.meshAdds.IsEmpty() ||
        !changes.removes.IsEmpty() || !changes.adds.IsEmpty() || !changes.meshUpdates.IsEmpty() ||
        !changes.transforms.IsEmpty() || !changes.instanceGroupUpdates.IsEmpty() ||
        !changes.splineMeshUpdates.IsEmpty() || !changes.customPrimitiveDataUpdates.IsEmpty() ||
        !changes.parameterCollectionUpdates.IsEmpty() || !changes.boundsUpdates.IsEmpty() ||
        !changes.flagUpdates.IsEmpty() || !changes.sectionStateUpdates.IsEmpty() ||
        !changes.instanceLods.IsEmpty() || !changes.skinPoses.IsEmpty() ||
        !changes.materialAssignments.IsEmpty() || !changes.meshRemoves.IsEmpty() ||
        !changes.materialRemoves.IsEmpty() || !changes.subsurfaceProfileRemoves.IsEmpty() ||
        !changes.lightRemoves.IsEmpty() || !changes.lightAdds.IsEmpty() ||
        !changes.lightUpdates.IsEmpty() || !changes.lightTransforms.IsEmpty() ||
        !changes.reflectionCaptureRemoves.IsEmpty() || !changes.reflectionCaptureAdds.IsEmpty() ||
        !changes.reflectionCaptureUpdates.IsEmpty() ||
        !changes.reflectionCaptureRefreshes.IsEmpty() || !changes.decalRemoves.IsEmpty() ||
        !changes.decalAdds.IsEmpty() || !changes.decalUpdates.IsEmpty() ||
        !changes.localFogVolumeRemoves.IsEmpty() || !changes.localFogVolumeAdds.IsEmpty() ||
        !changes.localFogVolumeUpdates.IsEmpty() || !changes.heterogeneousVolumeRemoves.IsEmpty() ||
        !changes.heterogeneousVolumeAdds.IsEmpty() ||
        !changes.heterogeneousVolumeUpdates.IsEmpty() ||
        !changes.virtualTextureVolumeRemoves.IsEmpty() ||
        !changes.virtualTextureVolumeAdds.IsEmpty() ||
        !changes.virtualTextureVolumeUpdates.IsEmpty() ||
        !changes.virtualTextureInvalidates.IsEmpty() || !changes.terrainRemoves.IsEmpty() ||
        !changes.terrainAdds.IsEmpty() || !changes.terrainUpdates.IsEmpty() ||
        !changes.terrainEditorFlagUpdates.IsEmpty() ||
        !changes.terrainCustomPrimitiveDataUpdates.IsEmpty() ||
        !changes.terrainPolyteUpdates.IsEmpty() || !changes.terrainEditorDisplayUpdates.IsEmpty() ||
        !changes.lightmapAtlasAdds.IsEmpty() || !changes.lightmapAtlasReplaces.IsEmpty() ||
        !changes.lightmapAtlasRemoves.IsEmpty() || !changes.volumeLightmapAdds.IsEmpty() ||
        !changes.volumeLightmapUses.IsEmpty() || !changes.volumeLightmapRemoves.IsEmpty() ||
        !changes.sparseVolumeTextureAdds.IsEmpty() || !changes.sparseVolumeTextureRemoves.IsEmpty();
    return lists || changes.skyLightChanged || changes.fogChanged || changes.skyAtmosphereChanged ||
           changes.volumetricCloudChanged || changes.stationaryLightOverlapChanged ||
           changes.lightmapTexelMarksChanged || !changes.engineDefaultMaterial.IsNull() ||
           changes.releaseEngineDefaultMaterial;
}

inline bool HasSceneChanges(const SceneChangeList& changes) noexcept {
    return HasDrawnSceneChanges(changes) || !changes.indirectMeshes.IsEmpty() ||
           !changes.meshPrepares.IsEmpty();
}

// 장면을 바꾸지 않지만 렌더러가 한 번은 받아야 하는 요청이 있는지다. 그릴 view와 바뀜이 없는
// packet도 이것이 참이면 보내야 한다. 프레임마다 다시 싣는 요청(SVT 스트리밍)은 세지 않는다.
inline bool HasSceneRequests(const SceneChangeList& changes) noexcept {
    return !changes.virtualTexturePreloads.IsEmpty();
}

// 이미 있는 전역 값(머티리얼·profile·라이트맵 atlas)의 내용을 바꾸는가다. 전역 값은 한 packet에만
// 실리지만 모든 장면의 그림이 달라질 수 있으므로, 참이면 packet의 장면만이 아니라 모든 장면을 다시
// 그린다.
inline bool HasSharedContentChanges(const SceneChangeList& changes) noexcept {
    return !changes.materialReplaces.IsEmpty() || !changes.materialUpdates.IsEmpty() ||
           !changes.subsurfaceProfileUpdates.IsEmpty() || !changes.toonProfileUpdates.IsEmpty() ||
           !changes.specularProfileUpdates.IsEmpty() || !changes.lightmapAtlasReplaces.IsEmpty();
}

} // namespace rocks::render
