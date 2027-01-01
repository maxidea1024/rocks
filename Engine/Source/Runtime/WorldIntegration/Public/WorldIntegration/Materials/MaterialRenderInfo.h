#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <MaterialSchema/PolyteMaterialSupport.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>
#include <Object/AssetId.h>
#include <RenderData/RenderMaterialDesc.h>
#include <World/Textures/RenderTargetRef.h>
#include <WorldIntegration/Materials/MaterialTextureScale.h>
#include <WorldIntegration/Materials/SpecularProfileRenderData.h>
#include <WorldIntegration/Materials/ToonProfileRenderData.h>

// 머티리얼 렌더 캐시 항목의 상태·표시 값이다(Docs/Design/Renderer 23.7절 RS0b4b —
// MaterialRenderCache).
namespace rocks {

enum class MaterialRenderState : uint8 {
    // 에셋을 기다린다.
    Loading,
    // 참조 텍스처의 렌더 handle을 기다린다(텍스처 캐시가 Uploading·Ready·Failed·CpuPlaceholder가 될
    // 때까지).
    WaitingTextures,
    // 기술이 정해졌다(렌더러에 보낼 수 있다).
    Ready,
    // 로드·해석 실패다(장면은 null 머티리얼 — 엔진 기본 머티리얼로 대체된다).
    Failed
};

// 머티리얼을 쓰는 쪽이 그 텍스처의 크기를 재는지다(Docs/Design/TextureStreaming 5.7.4절).
// 머티리얼의 사용자를 더하고 빼는 함수가 받는다.
enum class MaterialUserKind : uint8 {
    // 재지 않는다(데칼, 후처리, UI, 광원 함수, 지형 등). 이 사용자가 있는 동안 그 머티리얼의
    // 텍스처는 모든 mip을 요구한다.
    Unmeasured,
    // 잰다. 쓰는 쪽이 텍스처마다 화면에 보이는 크기를 TextureUseRecorder로 따로 알린다.
    Measured
};

ROCKS_WORLDINTEGRATION_API const char* MaterialRenderStateName(MaterialRenderState state) noexcept;

// desc는 Ready일 때만 있고 그 항목이 지워질 때까지(마지막 Release·Shutdown) 유효하다. desc의
// artifact span은 캐시가 잡은 lease가 살린다(RenderMaterialDesc 수명 규칙).
struct MaterialRenderInfo {
    MaterialRenderState state = MaterialRenderState::Loading;
    // 판마다 다른 번호다(0은 항목이 없음). desc를 옮겨 만든 것(에디터의 UI 머티리얼 미리보기)이
    // 새 판인지 안다. 저장하지 않은 기본값이 바뀌어도 새 번호다. 텍스처만 새 판이 되면
    // 그대로다.
    uint64 version = 0;
    ErrorCode error = ErrorCode::None;
    const render::RenderMaterialDesc* desc = nullptr;
    // desc.textures 칸마다 텍스처 에셋 id다(null이면 텍스처 없음 — 요청 실패 칸 포함). desc와 같은
    // 수명이다(Ready일 때만). UI 에셋 brush가 칸마다 자기 텍스처 기록을 잇는 데 쓴다(Docs/Design/
    // UiToolkit 41.16절 6항).
    Span<const AssetId> textureAssets;
    // textureAssets 칸마다 텍스처 요청 오류다(None이면 요청함 또는 원래 없는 칸). 요청이 실패한
    // 칸은 textureAssets가 null이고 여기 오류가 있다 — 장면은 그 텍스처 없이 그리고, UI 에셋
    // brush는 그 머티리얼을 Failed로 둔다(41.16절 6항). 수명은 textureAssets와 같다.
    Span<const ErrorCode> textureErrors;
    // 텍스처를 메시 UV의 몇 배로 읽는지다(Docs/Design/TextureStreaming 5.7.6절). (텍스처, UV
    // 채널)마다 하나이고, 어느 셰이더도 읽지 않는 텍스처는 없다. 파라미터 값에 따라 달라진다.
    // 수명은 textureAssets와 같다.
    Span<const MaterialTextureScale> textureScales;
    // desc.textures 칸마다 실행 중 render target이다(아니면 null — 그 칸은 textureAssets에서
    // null이다). 런타임 머티리얼만 갖고 나머지는 비어 있다. 수명은 textureAssets와 같다.
    Span<const RuntimeRenderTargetId> renderTargets;
    // artifact 주인 번호 공간 순 subsurface profile 에셋과 그 값이다(ResolveMaterialReferenceTables
    // subsurfaceProfiles — Docs/Design/Renderer 32.6.12절). 렌더러 profile id는 장면 연결이 매긴다
    // (RenderSceneConnection): desc는 subsurfaceProfileCount만 채우고 subsurfaceProfiles는 비워
    // 두므로, profile이 있는 머티리얼의 desc를 그대로 렌더러에 넘기면 InvalidArgument(수 불일치)다
    // — id를 채운 복사본을 넘긴다. 수명은 textureAssets와 같다.
    Span<const AssetId> subsurfaceProfileAssets;
    Span<const material::SubsurfaceProfileSettings> subsurfaceProfileSettings;
    // 인스턴스 profile override다(ResolveMaterialSubsurfaceProfileOverride — null이면 없음).
    // subsurfaceProfileOverrideSettings는 override가 있을 때만 가리킨다.
    AssetId subsurfaceProfileOverride;
    const material::SubsurfaceProfileSettings* subsurfaceProfileOverrideSettings = nullptr;
    // 같은 규칙의 toon profile이다(Docs/Design/ToonShading 5절): desc는 toonProfileCount만 채운다.
    // toonProfileOverrideData는 override가 있을 때만 가리킨다.
    Span<const AssetId> toonProfileAssets;
    Span<const SharedPtr<ToonProfileRenderData>> toonProfiles;
    AssetId toonProfileOverride;
    const SharedPtr<ToonProfileRenderData>* toonProfileOverrideData = nullptr;
    // 같은 규칙의 specular profile이다(Docs/Design/LayeredSurface 12.3절): desc는
    // specularProfileCount만 채운다.
    Span<const AssetId> specularProfileAssets;
    Span<const SharedPtr<SpecularProfileRenderData>> specularProfiles;
    AssetId specularProfileOverride;
    const SharedPtr<SpecularProfileRenderData>* specularProfileOverrideData = nullptr;
    // 후처리 머티리얼(desc->postProcess가 있을 때)의 섞기 재료다(Docs/Design/Renderer 51.9.7절 —
    // PostProcessMaterialBlender). rootMaterial은 사슬 끝의 Material, isInstance는 이 에셋이
    // 인스턴스인가다. baseValues는 desc->parameters 순서의 기반 머티리얼 값이다(인스턴스 override를
    // 적용하지 않은 값). 다른 영역이면 비어 있다. 수명은 desc와 같다.
    AssetId rootMaterial;
    bool isInstance = false;
    Span<const Vec4d> baseValues;
    // sparse volume texture 표 칸마다 SVT 에셋 id다(null이면 없음 —
    // BuildMaterialSparseVolumeTextureTable, Docs/Design/MaterialSystem 6.14절 8항). 렌더러 SVT
    // id는 장면 연결이 매긴다: desc는 referencedSparseVolumeTextureCount만 채우고
    // sparseVolumeTextures는 비워 두므로, SVT가 있는 머티리얼의 desc를 그대로 렌더러에 넘기면
    // InvalidArgument(수 불일치)다 — id를 채운 복사본을 넘긴다. 수명은 textureAssets와 같다.
    Span<const AssetId> sparseVolumeTextureAssets;
    // 물리 재질 출력 번호마다의 재질 에셋이다(Docs/Design/MaterialSystem 21.5절). 렌더러가 답한
    // 출력 번호를 재질로 바꾸는 쪽이 쓴다. 그런 출력이 없는 머티리얼은 빈다. 수명은 textureAssets와
    // 같다.
    Span<const AssetId> physicalMaterialOutputs;
    // 가장 나중의 새 판을 보이지 못했는가다(Docs/Design/RocksStrata 50.4절 — 로드·셰이더 실패. 이
    // 값들은 마지막으로 성공한 판이다). 다음 새 판이 보이면 거짓이 된다. 새 판이 없으면 거짓이다.
    bool refreshFailed = false;
    // 새 판을 준비하고 있다. refreshFailed와 함께 참이면 실패한 판 다음의 판이다.
    bool isRefreshing = false;
    // 더 새로운 판이 있거나 있을 수 있는가다: 새 판을 준비하고 있거나, 텍스처의 새 판을 기다리는
    // 칸이 있거나, 에셋 바꾸기(AssetManager::RefreshAssets)가 아직 끝나지 않았다. 저장한 내용
    // 그대로 그린 것만 받는 쪽(지형 grass map)이 본다. 화면은 이 동안 지금 판을 그린다.
    bool refreshPending = false;
    // 이 값의 번호다. 새 판을 보이거나 텍스처의 새 판으로 칸을 바꾸면 오른다. 캐시 안에서 0이
    // 아니고 겹치지 않는다(에셋을 놓았다가 다시 잡아도 새 번호다).
    uint64 revision = 0;
    // 첫 SVT 파라미터의 유효 값이다(FindFirstSparseVolumeTextureParameter — Docs/Design/Renderer
    // 47.5g절 6). 이종 볼륨이 해상도·프레임을 받고 스트리밍을 요청할 SVT다. 파라미터가 없거나 값이
    // null이면 null이다.
    AssetId firstSparseVolumeTexture;
    // 이 머티리얼의 섹션을 Polyte로 그릴 수 있는지다(Docs/Design/Polyte 8.1.1절). desc가 있을 때만
    // 뜻이 있다.
    material::PolyteMaterialSupport polyte = material::PolyteMaterialSupport::Opaque;
    // Polyte로 그릴 때 대신 쓸 머티리얼이다(ResolveMaterialPolyteOverride — Docs/Design/Polyte
    // 12.4절). 없거나 자기 자신이면 null이다. 이 캐시는 그 머티리얼을 로드하지 않는다. 쓰는 쪽이
    // 따로 잡는다.
    AssetId polyteOverride;
    // 텍스처를 읽어 표면의 모양을 정할 수 있는가다(마스크, WPO, PDO, 변위). 텍스처의 큰 mip이
    // 올라오면 모양을 그려 둔 것(그림자 캐시, voxel)을 다시 그려야 한다(Docs/Design/
    // TextureStreaming 5.7.7절). 셰이더가 그 자리에 텍스처를 실제로 쓰는지는 보지 않는다. 쿠킹한
    // 셰이더 형식 가운데 하나라도 그러면 참이다. desc가 있을 때만 뜻이 있다.
    bool hasTexturedShape = false;
    // 가상 텍스처의 페이지에 그리는 출력이 있는가다(엔진 기본 머티리얼은 늘 있다). 없으면 그
    // 머티리얼의 섹션은 페이지에 그리지 않는다. 쿠킹한 셰이더 형식 가운데 하나라도 있으면 참이다.
    // desc가 있을 때만 뜻이 있다.
    bool drawsVirtualTextures = false;
    // 표면이 메시의 bounds 밖으로 나갈 수 있는 길이(cm)다. 앞은 정점을 미는 길이(WPO)로 world의
    // 길이이고, 뒤는 변위로 인스턴스 배율 1의 길이다. 쓰지 않으면 0이다. WPO의 한도를 정하지 않은
    // 머티리얼도 0이다: 얼마나 나갈지 모르므로 렌더러도 bounds를 키우지 않는다.
    float worldOffsetReach = 0.0f;
    float displacementReach = 0.0f;
};

// 준비가 끝난 머티리얼 새 판을 지금 보일지다(Docs/Design/RocksStrata 49.4절 2항).
enum class MaterialNextVerdict : uint8 {
    // 지금 바꾼다.
    Publish,
    // 아직 바꾸지 않는다(셰이더 묶음을 기다린다 — 다음 프레임에 다시 묻는다).
    Wait,
    // 버린다(셰이더를 만들지 못했다 — 옛 판이 남는다). 까닭은 판정하는 쪽이 로그로 남긴다.
    Drop
};

// 새 판 하나를 판정한다. next는 새 판의 표시 값이다(부르는 동안만 유효).
using MaterialNextJudge = MaterialNextVerdict (*)(void* context, AssetId material,
                                                  const MaterialRenderInfo& next) noexcept;

} // namespace rocks
