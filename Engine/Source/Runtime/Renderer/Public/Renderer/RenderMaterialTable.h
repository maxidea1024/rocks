#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialRuntime/MaterialConstantWorkspace.h>
#include <MaterialRuntime/MaterialRenderState.h>
#include <MaterialRuntime/MaterialTextureExtent.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialPostProcessTraits.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMaterialDesc.h>
#include <Renderer/RenderMaterialCollectionValues.h>
#include <Renderer/RenderSubsurfaceProfileTable.h>
#include <Renderer/RenderSpecularProfileTable.h>
#include <Renderer/RenderToonProfileTable.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCore/ShaderFormatFacts.h>

// 렌더 머티리얼 테이블이다(Docs/Design/Renderer 24.4절). 렌더 lane 소유이고 장면들이 같이 쓴다(메시
// 테이블과 같다). 행 = RenderMaterialId.slot.index다. 머티리얼마다 artifact를 (장치 형식, 품질)로
// 고르고, 쿠킹 데이터를 한 번 검증하고(ValidateCookedMaterial — 머티리얼 EC4c), 렌더 상태·상수
// 바이트(렌더 lane에서 EvaluateMaterialConstants)·판정을 만든다.
//
// 판정(머티리얼 단위 — section 판정의 재료):
//   - Draw: 지원(RendererSupportsMaterial이나 RenderTargetDrawSupported)·읽는 컬렉션 모두 있음·묶음
//   완결
//     (StaticMesh, Terrain, Polyte, RenderTargetQuad 정점 입력 가운데 하나, UserInterface는 UI
//     셰이더 — 엔진 기본 머티리얼은 StaticMesh)·자원 Ready. 어디에 그릴 수 있는지는 meshReady,
//     terrainReady, quadReady 등이 따로 말한다.
//   - Skip: 미지원·컬렉션 없음·묶음 불완전·자원 Failed(RS0b5부터 기본 머티리얼로 대체).
//   - Wait: 자원 Pending(문맥 없음 포함 — 그리지 않고 대체하지 않는다).
//
// 판정 문맥(RendererMaterialContext)이 장치·셰이더 라이브러리에 닿는 부분을 hook으로 준다. 문맥을
// 바꾸면 모든 머티리얼을 다시 판정한다.
//
// 바뀜은 둘로 나눈다(45.2.11절 TNR1c0). 구조(artifact·판정·렌더 상태)가 바뀌면 GPU 자원을 새로
// 만들고 쓰는 장면 행의 그리기 항목을 다시 만든다. 값(상수·텍스처)만 바뀌면 상수 버퍼와 텍스처
// 묶기만 바꾼다. 장면이 봐야 하는 머티리얼만 Changed()에 남는다(다음 ClearChanged까지).
//
// 사용 예(렌더러 적용 중):
//   if (auto added = materials.Add(change.id, change.desc); !added) { ... }
//   const RenderMaterial* material = materials.Find(id);
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::render {

// 머티리얼 단위 판정이다.
enum class RenderMaterialVerdict : uint8 {
    Draw,
    Skip,
    Wait
};

// Skip·Wait 원인이다(로그·시험).
enum class RenderMaterialReason : uint8 {
    None,
    // 렌더러가 지원하지 않는다(영역·블렌드·shading model·형식 등급 — 21.4절).
    Unsupported,
    // 파라미터 컬렉션을 쓴다(RS0b 미지원).
    Collections,
    // 셰이더 묶음이 traits가 요구하는 pass를 갖추지 않았다(23.3절).
    Incomplete,
    // 쿠킹 데이터 손상·형식 artifact 없음·상수 평가 실패·텍스처 Failed.
    Failed,
    // 텍스처가 아직 Pending이다.
    PendingTexture,
    // 판정 문맥이 없다(장치를 열기 전).
    NoContext,
    // section에 머티리얼이 없다(section 판정만 — 머티리얼 테이블에는 없다).
    NoMaterial,
    // section 머티리얼이 Surface 영역이 아니다(decal 머티리얼 등 — section 판정만, 30.5절 개정
    // 133).
    NotSurfaceDomain,
    // 묶음이 Project 집합에 없고 공급자가 컴파일 중이다(Pending·Ready — MaterialSystem 11.6절
    // MDS7: 영역 기본 머티리얼로 그리고 로그를 남기지 않는다).
    Compiling,
    // 묶음이 공급자 다시 만들기에서 빠졌다(Failed — 머티리얼마다 Error 한 번, job 진단은 공급자).
    CompileFailed,
    // 묶음에 Terrain 정점 입력 셰이더가 없다(머티리얼 사용 대상에 지형이 없음 — 지형 고르기만,
    // 45.2.12절 TNR1d2).
    NoTerrainShaders,
    // 묶음에 StaticMesh 정점 입력 셰이더가 없다(지형 조합 머티리얼을 메시에 배정함 — section
    // 판정만, 45.2.12절 TNR1d2).
    NoMeshShaders,
    // 묶음에 Polyte 셰이더가 없다(Polyte로만 그리는 인스턴스의 section 판정만 —
    // RenderInstancePolyteOnly, Docs/Design/Terrain 16.5절).
    NoPolyteShaders
};

// Skip·Wait 원인 이름이다(영어 — 로그).
ROCKS_RENDERER_API const char* RenderMaterialReasonName(RenderMaterialReason reason) noexcept;

// section을 무엇으로 그리는가다(23.6절 RS0b5).
enum class SectionMaterialChoice : uint8 {
    // section 머티리얼로 그린다.
    Own,
    // 엔진 기본 머티리얼로 그린다(머티리얼 없음·Skip).
    EngineDefault,
    // 그리지 않고 기다린다(자원 Pending·판정 문맥 없음).
    Wait,
    // 대체가 필요한데 기본 머티리얼이 없거나 그릴 수 없다(계약 위반 — 렌더러가 Fatal).
    MissingDefault
};

// 마지막 ClearChanged 뒤 장면이 봐야 하는 머티리얼 변화다(45.2.11절 TNR1c0).
enum class RenderMaterialChange : uint8 {
    // 없다(그림자 깊이에 닿지 않는 값만 바뀐 것도 여기다).
    None,
    // 값만 바뀌었고 그 머티리얼의 그림자 깊이가 값에 달렸다(ShadowDepthMaterialNeeded). 쓰는 행의
    // 그림자 서명만 바꾼다.
    ShadowValues,
    // 구조나 최대 WPO 변위가 바뀌었다(추가·엔진 기본 지정 포함). 쓰는 행의 그리기 항목을 다시
    // 만든다.
    Structure
};

struct RenderMaterial;

// section 머티리얼(own — 없거나 테이블에 없으면 nullptr)과 엔진 기본 머티리얼(없으면 nullptr)로
// 고른다. own이 Surface 영역이 아니면 Skip처럼 본다(메시는 표면 머티리얼만 그린다 — 30.5절 개정
// 133). own이 Draw면 Own, Wait면 Wait다. own이 없거나 Skip이면 기본 머티리얼이 Draw일 때
// EngineDefault, Wait일 때 Wait, 없거나 Skip이면 판정 문맥이 없을 때(hasContext 거짓 — 장치를 열기
// 전) Wait, 있을 때 MissingDefault다.
ROCKS_RENDERER_API SectionMaterialChoice ChooseSectionMaterial(const RenderMaterial* own,
                                                               const RenderMaterial* engineDefault,
                                                               bool hasContext) noexcept;

// 고른 결과의 이름이다(영어 — 로그).
ROCKS_RENDERER_API const char* SectionMaterialChoiceName(SectionMaterialChoice choice) noexcept;

class RenderSparseVolumeTextureTable;

// 판정 문맥이다(23.4절 개정 32). hook이 null이면 기본값을 쓴다.
struct RendererMaterialContext {
    // 장치 셰이더 형식이다(RendererSupportsMaterial과 artifact 고르기 — formatId 필수).
    shader::ShaderFormatFacts format;
    material::MaterialQualityLevel quality = material::MaterialQualityLevel::None;
    void* user = nullptr;
    // 묶음 완결 판정이다(RS0b3은 Project 셰이더 집합의 MaterialBundlePasses). null이면
    // Incomplete다. vertexInput은 그 정점 입력의 pass를 본다(StaticMesh는 meshReady, Terrain은
    // terrainReady). 둘 가운데 하나라도 완결이거나, polyteShaders나 targetDrawShaders가 참이면
    // 머티리얼은 그릴 수 있다.
    MaterialBundleState (*bundleState)(void* user, uint64 bundleId,
                                       shader::VertexInputTypeId vertexInput,
                                       const material::MaterialShaderTraitsFixed& traits) = nullptr;
    // 묶음 완결이 아닐 때 공급자 상태다(MaterialSystem 11.6절 MDS-3 세부 — RendererGpu는 Project
    // 집합에 있는 묶음이면 Unknown, 없으면 공급자의 BundleProvision). null이면 Unknown이다.
    MaterialBundleProvision (*bundleProvision)(void* user, uint64 bundleId) = nullptr;
    // 묶음에 Polyte로 셰이딩할 셰이더가 있는가다(Project 집합의 MaterialHasPolytePasses,
    // Docs/Design/Polyte 6.2.3절). 표면 영역만 묻는다. null이면 StaticMesh pass가 완결인 묶음은
    // 있다고 본다.
    bool (*polyteShaders)(void* user, uint64 bundleId,
                          const material::MaterialShaderTraitsFixed& traits) = nullptr;
    // 묶음에 render target에 그릴 셰이더가 있는가다(Project 집합의
    // MaterialHasRenderTargetDrawPasses, Docs/Design/RenderTargetTexture 7.3절). null이면 없다고
    // 본다.
    bool (*targetDrawShaders)(void* user, uint64 bundleId,
                              const material::MaterialShaderTraitsFixed& traits) = nullptr;
    // 텍스처 자원 상태다. null이면 Ready다.
    RenderResourceState (*textureState)(void* user, RenderTextureRef texture) = nullptr;
};

// 테이블 안의 머티리얼 하나다. 빌린 칸(artifacts·formatArtifacts)은 게임 lane lease가
// 살린다(RenderMaterialDesc 수명 규칙). parameters는 테이블이 갖는 사본이다 — 값 교체가
// 버려져도(할당 실패로 적용하지 못한 packet) 이미 놓은 값을 읽지 않는다.
struct RenderMaterial {
    explicit RenderMaterial(Allocator& allocator) noexcept
        : parameters(allocator), collections(allocator), textures(allocator),
          textureExtents(allocator), subsurfaceProfiles(allocator), toonProfiles(allocator),
          specularProfiles(allocator), sparseVolumeTextures(allocator), virtualTextures(allocator),
          userSceneTextureOverrides(allocator), textureReferences(allocator), constants(allocator) {
    }

    Array<material::MaterialParameterInfo> parameters;
    Span<const material::MaterialArtifact> artifacts;
    Span<const material::MaterialFormatArtifact> formatArtifacts;
    uint32 referencedTextureCount = 0;
    uint32 parameterCollectionCount = 0;
    // Material::parameterCollections 순 기본값(복사본)이다. 비었으면 컬렉션을 받지 않은 것이다.
    // 그리기는 MaterialCollectionAt으로 읽는다.
    Array<RenderMaterialCollectionValues> collections;
    // Material::referencedTextures 순(복사본)이다.
    Array<RenderTextureRef> textures;
    // textures와 같은 순서의 크기(쿠킹 mip 0 — 복사본)다. 상수 평가가 읽는다.
    Array<RenderTextureExtent> textureExtents;
    // artifact 주인 번호 공간 순 subsurface profile(복사본 — 살아 있는 profile마다 사용자 하나를
    // 잡는다)과 검증 테이블 크기, override(null이면 없음 — 있으면 사용자 하나)다(32.6.5절).
    Array<RenderSubsurfaceProfileId> subsurfaceProfiles;
    uint32 subsurfaceProfileCount = 0;
    RenderSubsurfaceProfileId subsurfaceProfileOverride;
    // toon profile 테이블과 override다(ToonShading 5절 — 사용자 수 규칙은 subsurface profile과
    // 같다).
    Array<RenderToonProfileId> toonProfiles;
    uint32 toonProfileCount = 0;
    RenderToonProfileId toonProfileOverride;
    // specular profile 테이블와 override다(LayeredSurface 12.3절 — 규칙은 같다).
    Array<RenderSpecularProfileId> specularProfiles;
    uint32 specularProfileCount = 0;
    RenderSpecularProfileId specularProfileOverride;
    // Material::referencedSparseVolumeTextures 순 SVT(복사본 — null은 없음 binding)와 검증 테이블
    // 크기다(48.10절 3).
    Array<RenderSparseVolumeTextureId> sparseVolumeTextures;
    uint32 referencedSparseVolumeTextureCount = 0;
    // RenderMaterialDesc::virtualTextures의 복사본이다. 수가 검증 테이블 크기다.
    Array<RenderVirtualTextureId> virtualTextures;
    // 마지막으로 받은 삽입 텍스처 내용의 번호다(RenderMaterialDesc::textureContentRevision).
    uint64 textureContentRevision = 0;
    // RenderMaterialDesc::lateTextureRevision이다. 가상 텍스처의 페이지를 다시 그릴지 정할 때만
    // 본다.
    uint64 lateTextureRevision = 0;
    // 후처리 속성(복사본 — 51.9.6절 PP6c, hasPostProcess가 거짓이면 기본값)과 사용자 장면 텍스처
    // 이름 바꾸기다.
    bool hasPostProcess = false;
    material::MaterialPostProcessTraits postProcess;
    Array<RenderUserSceneTextureOverride> userSceneTextureOverrides;
    Name sceneColorTextureName;
    // 최대 WPO 변위(cm, 0이면 제한 없음 — 53.5절)다.
    float maxWorldPositionOffset = 0.0f;
    // Polyte의 변위 값이다(traits.usesDisplacement일 때만 쓴다).
    RenderMaterialDisplacement displacement;
    // 고른 artifact(formatArtifacts가 가리키는 artifacts 번호 — 판정 문맥이 없거나 없으면
    // nullptr)다.
    const material::MaterialArtifact* artifact = nullptr;
    material::MaterialShaderTraitsFixed traits;
    material::MaterialRenderState state;
    // 셰이더 묶음 id(MaterialShaderBundleId(artifact.shaderSetId))다.
    uint64 bundleId = 0;
    // 묶음이 StaticMesh 정점 입력 pass를 모두 갖췄는가다(판정이 Draw·Wait일 때만 참일 수 있다).
    // 지형 조합 머티리얼은 Terrain 셰이더만 가져 거짓이고, 메시 section은 엔진 기본 머티리얼로
    // 바꾼다. 표면이 아닌 영역은 정점 입력이 없어 묶음이 완결이면 참이다.
    bool meshReady = false;
    // 묶음이 Terrain 정점 입력 pass를 모두 갖췄는가다(판정이 Draw·Wait일 때만 참일 수 있다). 표면이
    // 아닌 영역은 정점 입력이 없어 묶음이 완결이면 참이다.
    bool terrainReady = false;
    // render target에 그릴 셰이더가 있는가다(판정이 Draw·Wait일 때만 참일 수 있다,
    // Docs/Design/RenderTargetTexture 7.3절). UserInterface 머티리얼은 이것만 참이다.
    bool quadReady = false;
    // artifact 텍스처 slot마다 지금 읽는 textures·sparseVolumeTextures·virtualTextures 번호다
    // (MaterialTextureReference). 목록은 그대로 두고 파라미터가 가리키는 번호만 바꾼 갱신을
    // 알아본다.
    Array<uint32> textureReferences;
    // 상수 블록 float(floatVectors × 4 — 상수 블록 byte 그대로)다.
    Array<float> constants;
    RenderMaterialVerdict verdict = RenderMaterialVerdict::Wait;
    RenderMaterialReason reason = RenderMaterialReason::NoContext;
    // Draw 판정의 머티리얼이 Polyte 셰이더를 갖는가다. 거짓이면 쓰는 인스턴스를 대체 메시로 그린다.
    // meshReady와 따로다: 지형의 Polyte 조합(Docs/Design/Terrain 16.5절)은 이것만 참이다.
    bool polyteShaders = false;
    // 판정·렌더 상태·상수·텍스처가 바뀔 때마다 오른다(렌더러가 GPU 상수·텍스처 묶기를 이 값으로
    // 다시 만든다).
    uint64 revision = 0;
    // artifact·판정·렌더 상태가 바뀔 때만 오른다(렌더러가 셰이더까지 다시 여는 기준 — 45.2.11절).
    uint64 structureRevision = 0;
    // 그림자 깊이가 달라질 수 있는 마지막 변화의 번호다(테이블 전체 counter — 머티리얼끼리 겹치지
    // 않는다). 구조가 바뀌거나, ShadowDepthMaterialNeeded인 머티리얼의 값이 바뀌면 새 번호를
    // 받는다.
    uint64 shadowRevision = 0;
    // 쿠킹 데이터 전체를 검증했는가다. 값 갱신은 파라미터 테이블만 다시 본다(artifacts·
    // formatArtifacts와 수는 추가 때 값 그대로다).
    bool cookedDataValid = false;
    // DropContent가 내용을 놓았다. 다음 Replace까지 값 갱신을 받지 않고 지나간다.
    bool contentDropped = false;
};

// 머티리얼의 값만 바뀌어도 그림자 깊이가 달라질 수 있는가다. 그림자 깊이를 머티리얼 셰이더로
// 그리거나, Polyte 표면을 머티리얼이 민다.
ROCKS_RENDERER_API bool
MaterialValuesShapeDepth(const material::MaterialShaderTraitsFixed& traits) noexcept;

// 셰이더의 컬렉션 자리 slot(MaterialCollection0·1)이 읽는 컬렉션의 기본값이다(MaterialSystem
// 9.9절). artifact가 없거나, 컬렉션이 없거나, 배치가 쿠킹 때와 다르면 null이다. Draw 판정의
// 머티리얼은 모든 자리가 있다.
ROCKS_RENDERER_API const RenderMaterialCollectionValues*
MaterialCollectionAt(const RenderMaterial& material, uint32 slot) noexcept;

// 텍스처 매개변수 하나를 다른 텍스처로 바꾸는 값이다(EvaluateConstants — 크기는 쿠킹 mip 0).
struct RenderMaterialTextureOverride {
    uint32 parameter = 0;
    RenderTextureRef texture;
    RenderTextureExtent extent;
};

class ROCKS_RENDERER_API RenderMaterialTable {
public:
    explicit RenderMaterialTable(Allocator& allocator) noexcept;

    RenderMaterialTable(const RenderMaterialTable&) = delete;
    RenderMaterialTable& operator=(const RenderMaterialTable&) = delete;

    // 판정 문맥을 바꾸고 모든 머티리얼을 다시 판정한다(context가 null이면 문맥 없음 — 모두 Wait).
    void SetContext(const RendererMaterialContext* context) noexcept;

    bool HasContext() const noexcept {
        return hasContext_;
    }

    // adds의 머티리얼을 넣을 행 용량을 확보한다(RenderIdIndexLimit를 넘는 index는 세지 않는다).
    // 오류: 할당 실패(테이블은 그대로).
    Result<void> Reserve(Span<const RenderMaterialAdd> adds) noexcept;

    // profile 테이블이다(32.6.5절 — 렌더러가 생성 때 준다). 머티리얼이 가리키는 profile의 행을 상수
    // 입력으로 쓰고 사용자 수를 잡는다. null이면 profile을 가리키는 머티리얼 추가·갱신이
    // NotFound다. 머티리얼을 넣기 전에 정하고 바꾸지 않는다(잡은 사용자 수가 그 테이블에 있다).
    void SetSubsurfaceProfiles(RenderSubsurfaceProfileTable* profiles) noexcept {
        profiles_ = profiles;
    }

    // toon profile 테이블이다(ToonShading 5절 — 규칙은 SetSubsurfaceProfiles와 같다).
    void SetToonProfiles(RenderToonProfileTable* profiles) noexcept {
        toonProfiles_ = profiles;
    }

    // specular profile 테이블이다(LayeredSurface 12.3절 — 규칙은 SetSubsurfaceProfiles와 같다).
    void SetSpecularProfiles(RenderSpecularProfileTable* profiles) noexcept {
        specularProfiles_ = profiles;
    }

    // SVT 테이블이다(48.10절 3 — 렌더러가 생성 때 준다). 머티리얼 추가·갱신이 null이 아닌 SVT id가
    // 살아 있는지 본다(사용자 수는 잡지 않는다 — 나중에 지워진 SVT는 binding 조회가 없음으로 본다).
    // null이면 SVT를 가리키는 머티리얼 추가·갱신이 NotFound다.
    void SetSparseVolumeTextures(const RenderSparseVolumeTextureTable* table) noexcept {
        sparseVolumeTextureTable_ = table;
    }

    // 머티리얼을 넣고 판정한다. 오류: InvalidArgument(null id, RenderIdIndexLimit 이상 index,
    // textures 수가 referencedTextureCount와 다름, profile 표들의 수가 desc의 수와
    // 다름, sparseVolumeTextures 수가 referencedSparseVolumeTextureCount와 다름, 갱신의
    // virtualTextures 수가 추가 때와 다름), NotFound(살아 있지 않은 profile·override·SVT),
    // AlreadyExists(같은 index가 살아 있음), StaleHandle(그 index의 지난 generation 이하), 할당
    // 실패(테이블은 그대로). 쿠킹 데이터 손상은 오류가 아니라 자원 Failed(판정 Skip, Log Error 한
    // 번)다.
    Result<void> Add(RenderMaterialId id, const RenderMaterialDesc& desc) noexcept;

    // 살아 있는 머티리얼의 기술 전체를 바꾸고 다시 판정한다(다시 쿠킹한 머티리얼 — artifact·칸 수가
    // 달라도 된다). id와 사용자 수는 그대로이고, 판정이 같아도 revision을 올리고 바뀐 목록에
    // 넣는다(장면이 section 판정을, 렌더러가 GPU 자원을 다시 만든다). 오류: StaleHandle(살아 있지
    // 않은 id), InvalidArgument·NotFound(Add와 같다), 할당 실패 — 모두 머티리얼은 그대로다.
    Result<void> Replace(RenderMaterialId id, const RenderMaterialDesc& desc) noexcept;

    // 빌린 쿠킹 데이터(artifact·파라미터)와 텍스처를 놓고 Failed로 판정한다(section은 엔진 기본
    // 머티리얼로 그린다). id와 사용자 수는 그대로다. Replace가 실패했는데 보낸 쪽이 옛 데이터를
    // 놓을 때 부른다. 없는 id는 무동작이다.
    void DropContent(RenderMaterialId id) noexcept;

    // 파라미터·텍스처·profile·SVT를 바꾸고 다시 판정한다. 오류: StaleHandle(살아 있지 않은 id),
    // InvalidArgument(textures 수가 referencedTextureCount와,
    // profile·sparseVolumeTextures 수가 추가 때의 수와 다름), NotFound(살아 있지 않은
    // profile·override·SVT), 할당 실패(머티리얼은 그대로). DropContent가 내용을 놓은 머티리얼은
    // 비교할 값이 없으므로 아무것도 바꾸지 않고 성공한다(실패는 그때 한 번 알렸다).
    Result<void> Update(const RenderMaterialUpdate& update) noexcept;

    // 머티리얼을 지우고 잡은 profile 사용자를 놓는다. 오류: StaleHandle(살아 있지 않은 id),
    // Busy(section 사용자가 남음 — 남는다).
    Result<void> Remove(RenderMaterialId id) noexcept;

    // 판정이 Wait인 머티리얼을 다시 판정한다(텍스처 Pending → Ready 등 — 렌더러가 프레임마다
    // 부른다).
    void RefreshWaiting() noexcept;

    // 살아 있는 머티리얼이다(없으면 nullptr).
    const RenderMaterial* Find(RenderMaterialId id) const noexcept;

    // id 머티리얼의 상수를 values(파라미터마다 숫자 값)로 다시 평가해 out 끝에 더한다(51.9.7절
    // PP6d — view만의 값으로 그리는 후처리 머티리얼). values는 머티리얼의 파라미터 표와 같은
    // 순서·길이다. 텍스처 크기는 textures가 바꾼 매개변수만 그 크기이고 나머지와 profile 행은
    // 머티리얼의 것이다. 머티리얼은 바뀌지 않는다.
    // 오류(out은 그대로): StaleHandle(살아 있지 않은 id), InvalidArgument(판정이 Draw가 아님,
    // 길이가 다름), CorruptData(평가 실패), 할당 실패.
    Result<void>
    EvaluateConstants(RenderMaterialId id, Span<const Vec4d> values, Array<float>& out,
                      Span<const RenderMaterialTextureOverride> textures = {}) noexcept;

    bool Contains(RenderMaterialId id) const noexcept {
        return Find(id) != nullptr;
    }

    // section 사용자 수를 올리고 내린다(살아 있는 id 전제 — 아니면 Fatal).
    void AddUser(RenderMaterialId id) noexcept;
    void RemoveUser(RenderMaterialId id) noexcept;

    uint32 UserCount(RenderMaterialId id) const noexcept;

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    // 엔진 기본 머티리얼을 정한다(23.6절). 사용자 하나를 잡아 지워지지 않게 하고, 바꾸면 옛 것의
    // 사용자를 놓는다. 렌더러 전역이라 월드를 내려도 남는다(놓기는 ReleaseEngineDefault). 정하거나
    // 바꾸면 id를 바뀐 목록에 넣는다(Skip section이 있는 행을 다시 만든다). 오류: StaleHandle(살아
    // 있지 않은 id — 그대로), 할당 실패(그대로).
    Result<void> SetEngineDefault(RenderMaterialId id) noexcept;
    // 엔진 기본 머티리얼의 사용자를 놓는다(SceneChangeList::releaseEngineDefaultMaterial — 이
    // 뒤에야 그 머티리얼을 지울 수 있다). 정하지 않았으면 무동작이다. 모든 장면이 빠진 뒤에만
    // 부른다(대체가 필요한 section이 남으면 MissingDefault다).
    void ReleaseEngineDefault() noexcept;

    RenderMaterialId EngineDefault() const noexcept {
        return engineDefault_;
    }

    // 엔진 기본 머티리얼이다(정하지 않았으면 nullptr).
    const RenderMaterial* FindEngineDefault() const noexcept {
        return Find(engineDefault_);
    }

    // 살아 있는 머티리얼 가운데 predicate(const RenderMaterial&)가 참인 것이 있는가다.
    template <typename Predicate>
    bool AnyOf(Predicate&& predicate) const noexcept {
        for (usize index = 0; index < materials_.Size(); ++index) {
            if (alive_[index] && predicate(materials_[index])) {
                return true;
            }
        }

        return false;
    }

    // 마지막 ClearChanged 뒤 장면이 봐야 하는 머티리얼이다(추가 포함, 순서는 처음 바뀐 순, 하나씩).
    // 그림자 깊이에 닿지 않는 값만 바뀐 머티리얼은 없다.
    Span<const RenderMaterialId> Changed() const noexcept {
        return changed_.View();
    }

    // id가 마지막 ClearChanged 뒤 어떻게 바뀌었는가다(살아 있지 않거나 null이면 None).
    RenderMaterialChange ChangeOf(RenderMaterialId id) const noexcept {
        return IsLive(id) ? changes_[id.slot.index] : RenderMaterialChange::None;
    }

    // 마지막 ClearChanged 뒤 판정 문맥을 바꿨는가다(장면이 모든 행을 다시 만든다 — 문맥 유무가
    // 머티리얼 없는 section의 Wait·MissingDefault를 가른다).
    bool ContextChanged() const noexcept {
        return contextChanged_;
    }

    // 머티리얼 하나의 revision이 오르거나 엔진 기본 머티리얼·문맥이 바뀔 때마다 오른다(값이 같으면
    // 어떤 머티리얼도 바뀌지 않았다 — 머티리얼 내용을 따라가는 쪽이 행을 다시 볼지 가린다).
    uint64 Revision() const noexcept {
        return revision_;
    }

    void ClearChanged() noexcept;

private:
    bool IsLive(RenderMaterialId id) const noexcept;
    // 다시 판정하는 까닭이다. Textures는 판정·상수가 같아도 값 변화로 본다(텍스처 교체는 GPU가 새
    // 텍스처를 묶어야 하고, 내용 변화는 캐시된 그림자와 voxel이 낡는다). Context는 늘 구조 변화로
    // 본다(셰이더 집합이 바뀌었을 수 있다). 기술 전체를 바꾼 뒤에도 이것이다.
    enum class EvaluateCause : uint8 {
        Values,
        Textures,
        Context
    };
    // 머티리얼 하나를 다시 판정하고 바뀜을 적는다.
    void Evaluate(uint32 row, EvaluateCause cause = EvaluateCause::Values) noexcept;
    // 장면이 볼 변화를 적는다(None이면 그대로, 이미 적은 것보다 큰 변화만 남긴다). 용량은 추가 때
    // 행 수만큼 잡아 두어 실패하지 않는다.
    void MarkChanged(uint32 row, RenderMaterialChange change) noexcept;
    // slot의 텍스처 크기다(대상이 없으면 0).
    material::MaterialTextureExtent TextureExtentOf(const RenderMaterial& material,
                                                    const material::MaterialArtifact& artifact,
                                                    usize slot) const noexcept;
    // 상수 평가의 profile 행(profileRows_·toonProfileRows_·specularProfileRows_)을 채우고
    // subsurface 기본 칸의 행을 준다. 오류: 할당 실패.
    Result<uint32> FillProfileRows(const RenderMaterial& material) noexcept;
    void SetVerdict(uint32 row, RenderMaterialVerdict verdict,
                    RenderMaterialReason reason) noexcept;
    Result<void> CopyTextures(RenderMaterial& material, Span<const RenderTextureRef> textures,
                              Span<const RenderTextureExtent> extents) noexcept;
    // desc의 칸 수가 맞고 가리키는 profile·SVT가 살아 있는가다(Add·Replace가 같이 쓴다). 오류:
    // InvalidArgument, NotFound.
    Result<void> CheckDesc(const RenderMaterialDesc& desc) const noexcept;
    // desc를 material에 담는다(profile 사용자를 옮긴다 — CheckDesc 전제). 판정·revision은 건드리지
    // 않는다. 오류: 할당 실패(그대로).
    Result<void> StoreDesc(RenderMaterial& material, const RenderMaterialDesc& desc) noexcept;
    // null이 아닌 SVT가 모두 살아 있는가다(SVT 테이블이 없으면 모두 null일 때만 참).
    bool SparseVolumeTexturesLive(Span<const RenderSparseVolumeTextureId> ids) const noexcept;
    // material의 후처리 속성과 이름 바꾸기를 바꾼다. changed는 값이 달라졌는가다. 오류: 할당
    // 실패(그대로).
    Result<void> ReplacePostProcess(RenderMaterial& material,
                                    const material::MaterialPostProcessTraits* postProcess,
                                    Span<const RenderUserSceneTextureOverride> overrides,
                                    bool& changed) noexcept;

    Allocator* allocator_;
    RenderSubsurfaceProfileTable* profiles_ = nullptr;
    RenderToonProfileTable* toonProfiles_ = nullptr;
    RenderSpecularProfileTable* specularProfiles_ = nullptr;
    const RenderSparseVolumeTextureTable* sparseVolumeTextureTable_ = nullptr;
    // 상수 평가의 profile 행 입력이다(Evaluate 작업 공간).
    Array<uint32> profileRows_;
    Array<uint32> toonProfileRows_;
    Array<uint32> specularProfileRows_;
    RendererMaterialContext context_;
    bool hasContext_ = false;
    Array<uint32> generations_;
    Array<bool> alive_;
    Array<uint32> users_;
    Array<RenderMaterial> materials_;
    Array<RenderMaterialId> changed_;
    // 행마다 마지막 ClearChanged 뒤 변화다(changed_와 같은 내용).
    Array<RenderMaterialChange> changes_;
    // RenderMaterial::shadowRevision이 받는 번호다.
    uint64 shadowRevisionCounter_ = 0;
    uint64 revision_ = 0;
    Array<material::MaterialTextureExtent> extents_;
    material::MaterialConstantWorkspace workspace_;
    uint32 liveCount_ = 0;
    RenderMaterialId engineDefault_;
    bool contextChanged_ = false;
};

// 메시 섹션 하나를 무엇으로 그리는지와 그 까닭이다.
struct MeshSectionMaterial {
    SectionMaterialChoice choice = SectionMaterialChoice::Wait;
    RenderMaterialVerdict verdict = RenderMaterialVerdict::Skip;
    RenderMaterialReason reason = RenderMaterialReason::NoMaterial;
    // choice가 Own이나 EngineDefault일 때 그리는 머티리얼이다. 아니면 null이다.
    RenderMaterialId id;
    const RenderMaterial* material = nullptr;
};

// 섹션 머티리얼 own(null일 수 있다)으로 메시를 그릴 때의 선택이다. isPolyteOnly면 메시 셰이더 대신
// Polyte 셰이더가 있는지 본다. Volume 영역도 Own일 수 있다(볼륨 안개).
ROCKS_RENDERER_API MeshSectionMaterial ChooseMeshSectionMaterial(
    const RenderMaterialTable& materials, RenderMaterialId own, bool isPolyteOnly) noexcept;

} // namespace rocks::render
