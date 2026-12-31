#pragma once

#include <Base/Types.h>
#include <Graphics/PipelineState.h>
#include <RenderData/RenderIds.h>

// 그리기 항목 키다(Docs/Design/Renderer 22.3절, 23.4절 개정 32, 4.2절). 인스턴스의 section마다
// pass별로 만들고, 인스턴스 추가·행렬식 부호 변화·머티리얼 배정·쓰는 머티리얼의 판정 변화 때만 다시
// 만든다(캐시). 프레임마다 묶음은 가시 목록과 이 키로 만든다(22.7절).
namespace rocks::render {

// 렌더러 메시 pass다(23.4절 pass 분류 — UE FDepthPassMeshProcessor·FBasePassMeshProcessor).
enum class MeshPass : uint8 {
    // 위치 전용 depth다(WPO·PDO·마스크를 쓰지 않는 section — DepthPositionOnly*).
    PositionDepth = 0,
    // 머티리얼 depth다(WPO·PDO·마스크 section — DepthPassVertex·DepthPassPixel).
    MaterialDepth = 1,
    // 위치 전용 velocity다(마스크·WPO·PDO section은 MaterialVelocity다).
    Velocity = 2,
    // base pass다(모든 Draw section — ForwardOpaque*).
    BasePass = 3,
    // 그림자 depth(위치 + 법선 — WPO·마스크를 쓰지 않는 section, Renderer 26.5절)다. caster 판정이
    // RenderInstanceCastShadow 행만 넣는다.
    ShadowDepth = 4,
    // 머티리얼 그림자 depth(WPO 또는 마스크 section — ShadowDepthVertex·ShadowDepthPixel)다.
    ShadowMaterial = 5,
    // 투명(28.3절 RS5b — 투명 블렌드 section만, TranslucentVertex·TranslucentPixel)이다. view마다
    // 거리 정렬한 묶음(AppendTranslucentBatches)으로 그린다.
    Translucent = 6,
    // 굴절 누적(28.4절 RS5c — 굴절 머티리얼 section만, Translucent 항목과 함께 있다,
    // DistortionVertex·DistortionPixel)이다. 투명과 같은 묶음 규칙으로 그린다.
    Distortion = 7,
    // 물(32.13절 RS9d3a — SingleLayerWater 머티리얼 section만, SingleLayerWater* 타입)이다. 안개
    // 뒤·반투명 앞의 물 pass가 그린다(depth·velocity·base pass 항목은 없고 그림자 항목은 있다).
    SingleLayerWater = 8,
    // VoxelConeTracing 재질 voxel화(36.4b절 VC4a — 항목이 없는 그리기 전용 pass: 갱신 brick과 겹친
    // 행의 BasePass 항목을 VoxelMaterialVertex·VoxelMaterialPixel로 slice마다 그린다)다.
    VoxelMaterial = 9,
    // 편집 보기 모드 Wireframe(42.5c절 RN6c — 모든 Draw section)이다. WPO section은 section
    // 머티리얼(WireframeMaterialVertex·WireframeMaterialPixel), 나머지는 머티리얼 없이 엔진
    // 셰이더(WireframeVertex·WireframePixel)로 그린다.
    Wireframe = 10,
    // 볼륨 머티리얼 voxel화(40.5i절 VF5 — Volume 영역 section만, 메시 정점 없이 slice 사각형으로
    // VolumetricFogVoxelizeVertex·VolumetricFogVoxelizePixel)다. 볼륨 안개를 그리는 view만 묶는다.
    VolumetricFogVoxelize = 11,
    // 편집 hit proxy(49.4절 SP-RN2a — 불투명·마스크·물 Draw section)다. HitProxyMaterialNeeded
    // section은 section 머티리얼(HitProxyMaterialVertex·HitProxyMaterialPixel), 나머지는 머티리얼
    // 없이 엔진 셰이더(HitProxyVertex·HitProxyPixel)로 그린다(UE 기본 머티리얼 대체).
    HitProxy = 12,
    // 반투명 section의 편집 hit proxy(49.4절 — view가 반투명 선택을 허용할 때만 묶는다)다.
    HitProxyTranslucent = 13,
    // 편집 선택 깊이(49.5절 SP-RN2b — 항목이 없는 그리기 전용 pass: 선택·하위 선택 행의 HitProxy·
    // HitProxyTranslucent 항목을 컬 없이 EditorSelectionPixel·EditorSelectionMaterialPixel로
    // 그린다)다.
    EditorSelection = 14,
    // 반투명 조명 볼륨 voxel 표지(52.11절 TLV5b2 — 항목이 없는 그리기 전용 pass: view의 Translucent
    // 묶음을 ¼ 축소 viewport에 깊이 없이 TranslucencyVolumeMarkVertex·TranslucencyVolumeMarkPixel로
    // 그린다, UE EMeshPass::LumenTranslucencyRadianceCacheMark)다.
    TranslucencyVolumeMark = 15,
    // 물체별 반투명 그림자 깊이(52.12절 TLV6c2 — 항목이 없는 그리기 전용 pass: 반투명 그림자마다 그
    // 인스턴스의 Translucent 묶음을 atlas 타일에 깊이 없이 TranslucentShadowDepthVertex·
    // TranslucentShadowDepthPixel로 그린다, UE TranslucencyShadowDepth)다.
    TranslucentShadowDepth = 16,
    // custom depth(51.9.5절 PP6b — custom depth를 켠 행의 section만)다. CustomDepthMaterialNeeded
    // section은 section 머티리얼(DepthPassVertex·DepthPassPixel), 나머지는 머티리얼 없이 위치 전용
    // depth 셰이더로 그린다. custom depth 쓰기를 켜지 않은 반투명 section은 항목이 없다.
    CustomDepth = 17,
    // 하늘 메시(53.2절 FU2 — UE EMeshPass::SkyPass, isSky section만)다. base pass 셰이더로 base
    // pass의 마지막에 그리고 깊이는 시험만 한다. depth·velocity·base·그림자 항목이 없다.
    Sky = 18,
    // 머티리얼 velocity(53.5절 FU5 — 마스크·WPO·PDO·temporal 반응성 section,
    // VelocityMaterialVertex· VelocityMaterialPixel)다. 움직인 행과 켜진 WPO·화소 표시가 있는 행만
    // 그린다.
    MaterialVelocity = 19,
    // 반투명 velocity(54.6절 TS5a — 머티리얼이 켠 반투명 section만, UE
    // EMeshPass::TranslucentVelocity)다. 반투명 뒤에 깊이와 velocity를 함께 쓰고 서 있어도 그린다.
    TranslucentVelocity = 20,
    // motion vector offset을 내는 불투명·Masked section(54.7절 TS5b)이다. MaterialVelocity 대신
    // 그리고 velocity와 offset 텍스처를 함께 쓴다. 서 있어도 그린다.
    MotionVectorOffset = 21,
    // Radia 카드 캡처(37.5g절 — 항목이 없는 그리기 전용 pass: 카드 주인 행의 BasePass 항목을 카드
    // 카메라마다 RadiaCardCaptureVertex·RadiaCardCapturePixel로 그린다. 지형은 LOD 0의 격자를
    // 그린다, UE LumenCardCapture)다.
    RadiaCardCapture = 22,
    // 앞층 반사의 표면(37.5r절 RD9c — 표면 조명을 받는 반투명 section만, UE
    // EMeshPass::LumenFrontLayerTranslucencyGBuffer)이다. 깊이를 쓰며 맨 앞의 표면만 남긴다.
    RadiaFrontLayer = 23,
    // 편집 보기 모드 Lightmap Density(Ignis 14.19.3절 — 항목이 없는 그리기 전용 pass: view의
    // BasePass 항목을 그린다)다. 마스크나 WPO section은 section
    // 머티리얼(LightmapDensityMaterialVertex· LightmapDensityMaterialPixel), 나머지는 엔진
    // 셰이더(LightmapDensityVertex·LightmapDensityPixel)로 그린다.
    LightmapDensity = 24,
    // 런타임 가상 텍스처의 페이지다(Docs/Design/VirtualTexture 6장, UE EMeshPass::VirtualTexture).
    // 행에 항목이 없는 그리기 전용 pass다. 페이지마다 물체와 LOD를 따로 골라
    // (AppendRuntimeVirtualTextureDraws) RuntimeVirtualTextureVertex·RuntimeVirtualTexturePixel로
    // 그린다.
    RuntimeVirtualTexture = 25,
    // 가상 그림자의 풀(Docs/Design/VirtualShadows 8.1절, UE EMeshPass::VSMShadowDepth)이다. 행에
    // 항목이 없는 그리기 전용 pass다. ShadowDepth 항목을 광원과 페이지 단계마다 고른
    // 것(VirtualShadowMeshDraws)을 VirtualShadowDepthVertex·VirtualShadowDepthPixel로 그린다.
    VirtualShadowDepth = 26,
    // 같은 풀에 ShadowMaterial 항목을 그 머티리얼의 그림자 셰이더로 그린다. 역시 그리기 전용이다.
    VirtualShadowMaterial = 27
};

inline constexpr uint32 MeshPassCount = 28;

struct DrawItemKey {
    MeshPass pass = MeshPass::PositionDepth;
    RenderMeshId mesh;
    // section 머티리얼이 양면이면 None, 아니면 물체 행렬식이 음수면 Front(ShaderSystem 7.2절 8항 —
    // 감김이 뒤집힌다), 양수면 Back이다.
    graphics::CullMode cull = graphics::CullMode::Back;
    // 머티리얼을 묶는 pass(MaterialDepth·MaterialVelocity·BasePass)의 section 머티리얼이다. 위치
    // 전용 pass는 null이라 머티리얼이 달라도 같은 묶음이 된다.
    RenderMaterialId material;
    // 메시 section 번호다. Particles 행의 항목(메시가 null)은 입자 그리기 번호(ParticleDrawTable —
    // 53.13절 FU13)다.
    uint32 section = 0;
    // 라이트맵으로 그리는 BasePass·Translucent·SingleLayerWater 항목의 atlas(30.6.3절 — 없으면
    // null)다. 텍스처 묶음이 atlas마다 다르다.
    RenderLightmapAtlasId lightmapAtlas = {};
    // 메시 라이트맵 UV 채널이 든 UV 쌍 번호(채널 ÷ 2, 라이트맵을 받지 않으면 0)다. 정점 배치가
    // 읽는다. 굽지 않은 물체의 BasePass 항목도 갖는다(밀도 보기 — Ignis 14.19.3절).
    uint32 lightmapTexCoordPair = 0;

    bool operator==(const DrawItemKey&) const noexcept = default;
};

} // namespace rocks::render
