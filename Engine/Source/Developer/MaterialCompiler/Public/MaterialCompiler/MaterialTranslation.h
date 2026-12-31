#pragma once

#include <MaterialCompiler/MaterialPreviewRoot.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialDiagnosticInnerSite.h>
#include <MaterialCompiler/MaterialExpandedSite.h>
#include <MaterialCompiler/MaterialReachedNode.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCompiler/MaterialTargetField.h>
#include <MaterialCompiler/MaterialTranslationDependency.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <MaterialSchema/MaterialSurfaceLayout.h>
#include <NodeGraph/GraphDiagnostic.h>

// 머티리얼 그래프 번역의 결과다(Docs/Design/MaterialSystem 6.8절). 오류 진단이 하나라도 있으면
// succeeded가 거짓이고 module은 비어 있다. 경고·정보 진단은 성공해도 남는다.
//
// 수명: allocator는 결과보다 오래 살아야 한다. 진단의 Name은 번역 입력의 NamePool 토큰이다.
namespace rocks::material {

struct MaterialTranslation {
    explicit MaterialTranslation(Allocator& allocator) noexcept
        : module(allocator), diagnostics(allocator), userSceneTextures(allocator),
          physicalMaterialOutputs(allocator), dependencies(allocator),
          reachedUnknownNodes(allocator), expandedSites(allocator), innerSites(allocator) {
    }

    MaterialTranslation(const MaterialTranslation&) = delete;
    MaterialTranslation& operator=(const MaterialTranslation&) = delete;

    IrModule module;
    nodegraph::GraphDiagnosticList diagnostics;
    // 번역이 읽은 번역 대상 항목이다(6.9절 MS2b3 — 쿠킹이 번역 키에 넣는다).
    MaterialTargetFieldMask consultedTarget = NoMaterialTargetFields;
    // UserSceneTexture 노드가 읽는 이름이다(6.10절 MS2c4 — 처음 참조 순, 번호 k의 scene texture
    // id는 MaterialUserSceneTextureFirstId + k). pass가 이름으로 입력을 묶는다.
    Array<Name> userSceneTextures;
    // 물리 재질 출력의 재질 에셋 id다(MaterialCustomOutputKind::assetField — 21.4절). 칸 i가 출력
    // i이고 같은 재질이 여러 칸에 있을 수 있다. 성공한 번역에는 null id가 없다. 그런 출력 노드가
    // 없으면 빈다.
    Array<Guid> physicalMaterialOutputs;
    // 내보낸 shading model 집합 비트다(Renderer 14.2절 번호 — 6.11절, 8.3절 MaterialShaderTraits).
    uint32 shadingModels = 0;
    // 표면 저장 배치다(6.11절 LS-G3 — 예산 루프 결과, traits.surface로 간다).
    MaterialSurfaceLayout surfaceLayout{};
    // RVT 출력 노드의 연결된 속성 비트다(MaterialVirtualTextureOutput, UE
    // RuntimeVirtualTextureOutputAttributeMask — 6.11절 MS2d3). 0이면 RVT 출력이 없다.
    uint8 virtualTextureOutputMask = 0;
    // DeferredDecal 영역이 쓰는 속성(MaterialDecalWrite* 비트 — 연결 출력, Renderer 30.5절 개정
    // 133)이다. 다른 영역은 0이다.
    uint8 decalWrites = 0;
    // ClearCoat 아래 법선으로 번역했다(Renderer 32.4절 RS9a2 — ClearCoat를 내면 번역 대상 값,
    // 아니면 false). 생성 원문 CLEAR_COAT_BOTTOM_NORMAL·traits와 같은 값이다.
    bool clearCoatBottomNormal = false;
    // Eye 홍채 법선으로 번역했다(Renderer 32.10.4절 RS9b5b — Eye를 내면 번역 대상 값, 아니면
    // false). 생성 원문 IRIS_NORMAL·traits와 같은 값이다.
    bool irisNormal = false;
    // texcoord를 조작할 수 있는 노드를 번역했다(UE bPotentiallyManipulateTexCoords —
    // TextureCoordinate 노드, Coordinates를 이은 이름 있는 텍스처 parameter 샘플. 광원 함수 atlas
    // 호환 판정 재료 — Renderer 32.14.7절 RS9e4).
    bool manipulatesTexCoords = false;
    // 표면 뒤의 빛을 색으로 통과시키는 합성(정의 MATERIAL_COMPOSES_TRANSMITTANCE — LayeredSurface
    // 10.3절)을 쓰는가다.
    bool composesTransmittance = false;
    // 반투명 contact shadow 정의(MATERIAL_CONTACT_SHADOWS — Renderer 34.2절 RS10f)를 냈는가다.
    bool contactShadows = false;
    // 반투명 위 구름 정의(MATERIAL_CLOUD_FOGGING — Renderer 44.5f절 VC6h2)를 냈는가다. 렌더러는 늘
    // 구름 버퍼를 묶으므로 셰이더 traits에는 두지 않는다.
    bool cloudFogging = false;
    // 낸 반투명 조명 방식이다(생성 정의 TRANSLUCENCY_LIGHTING_MODE — Renderer 52.12절 TLV6a).
    // 반투명 blend ∧ Unlit 밖 모델이 아니면 SurfacePerPixelLighting(정의 없음)이다.
    TranslucencyLightingMode translucencyLightingMode =
        TranslucencyLightingMode::SurfacePerPixelLighting;
    // Forward+ screen-space 반사 설정을 읽었는가와 그 값이다(Renderer 34.2절 RS10d — 읽으면 생성
    // 원문 FORWARD_SCREEN_SPACE_REFLECTIONS·traits와 같은 값).
    ForwardScreenSpaceReflectionUse forwardScreenSpaceReflections =
        ForwardScreenSpaceReflectionUse::None;
    // 번역이 읽은 snapshot이다(6.12절 MS2e2 — 처음 읽은 순, 중복 없음).
    Array<MaterialTranslationDependency> dependencies;
    // 도달 판정 모드(입력 allStaticBranches)에서 결과에 닿는 자리 노드다(5.4절 V12 개정 65 — 값
    // 번호 순, 원본 문서 위치). 보통 번역은 비어 있다.
    Array<MaterialReachedNode> reachedUnknownNodes;
    // module 값의 원인 위치 가운데 펼친 사본인 것이다(처음 나온 순, 중복 없음).
    Array<MaterialExpandedSite> expandedSites;
    // 부른 함수 안에서 난 진단의 안쪽 자리다(진단 순서). 그 밖의 진단은 없다.
    Array<MaterialDiagnosticInnerSite> innerSites;
    // 번역한 텍스처 표본이 쓰는 샘플러 수다(V9 예산과 같은 셈 — 공유 샘플러는 세지 않는다).
    uint32 samplers = 0;
    // 정점에서 픽셀로 보내는 scalar 수다. 텍스처 좌표(채널마다 둘)와 사용자 보간을 합친다.
    uint32 interpolants = 0;
    // 미리보는 노드의 첫 출력이 색으로 바뀌기 전에 가진 채널 수(1–4)다. 색으로 바뀌는 값(속성 집합,
    // 표면)은 3이다. 노드 미리보기 번역이 아니면 0이다.
    uint8 previewComponents = 0;
    // 미리보는 노드의 값을 바꾸지 않고 이을 수 있는 자리다. 조명을 받은 모습으로 보려면 이 자리로
    // 다시 번역한다. 노드 미리보기 번역이 아니면 Color다.
    MaterialPreviewRoot previewRoot = MaterialPreviewRoot::Color;
    bool succeeded = false;
};

} // namespace rocks::material
