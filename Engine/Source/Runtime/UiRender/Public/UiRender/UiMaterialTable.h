#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialRuntime/MaterialConstantWorkspace.h>
#include <MaterialRuntime/MaterialRenderState.h>
#include <MaterialRuntime/MaterialTextureExtent.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialParameterCopy.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderHandle.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <UiCore/Rendering/UiMaterial.h>

// 렌더 lane의 UI 머티리얼 표다(Docs/Design/UiToolkit 41.11절 b3a). 게임 lane LaneUiRenderer가
// 복사한 머티리얼 자료(UiMaterialSource)를 넘겨받아 소유하고, Renderer RenderMaterialTable과 같은
// 순서로 판정한다. 그리기(파이프라인·상수 버퍼·텍스처 묶기)는 UiLaneRenderer가 이 표의 행으로
// 한다(b3b).
//
// 판정(Renderer와 같은 뜻 — 41.11절 5항):
//   - Draw: 그린다.
//   - Skip: 자기 머티리얼을 그릴 수 없다(대체 머티리얼 → tint 단색, ChooseUiMaterial).
//   - Wait: 그리지 않고 기다린다(문맥 없음·텍스처 첫 업로드 중).
//
// 사용 예(렌더 lane — 시험은 표를 직접 쓴다):
//   UiMaterialTable table(allocator);
//   table.SetContext(&context);
//   auto source = UiMaterialSource::TryCopy(desc, allocator);
//   table.Create(id, Move(source.Value()), textures);
//   const UiMaterialRow* row = table.Find(id);
//   switch (ChooseUiMaterial(row, table.FindDefault(), table.HasContext())) { ... }
//
// 스레드: 렌더 lane 전용이다(시험은 한 스레드).
namespace rocks::ui {

enum class UiMaterialVerdict : uint8 {
    Draw,
    Skip,
    Wait
};

// Skip·Wait 원인이다(Renderer RenderMaterialReason과 같은 뜻 + NoProjectSet).
enum class UiMaterialReason : uint8 {
    None,
    // UI pass를 그릴 수 없는 머티리얼이다(영역·형식 등급 — UiMaterialPassShouldCompile 거짓).
    Unsupported,
    // 파라미터 컬렉션을 쓴다(아직 미지원).
    Collections,
    // Project 셰이더 집합에 UI 묶음(정점 + 픽셀 순열 둘)이 없다.
    Incomplete,
    // 쿠킹 데이터 손상·형식 artifact 없음·상수 평가 실패·텍스처 실패(해제·생성 실패·종류).
    Failed,
    // 텍스처 첫 업로드가 끝나지 않았다.
    PendingTexture,
    // 판정 문맥이 없다(장치를 열기 전).
    NoContext,
    // Project 셰이더 집합이 아예 없다(개발 공급자 실행 — 머티리얼마다 로그하지 않는다).
    NoProjectSet
};

// 원인 이름이다(영어 — 로그·시험).
ROCKS_UIRENDER_API const char* UiMaterialReasonName(UiMaterialReason reason) noexcept;

// 텍스처 칸 값의 종류다(41.11절 4항).
enum class UiMaterialTextureKind : uint8 {
    // 칸에 텍스처가 없다(NoUiTexture). 기본 흰 텍스처로 그린다.
    None,
    // 해제됐거나 모르는 UiTextureId다. 실패(Skip·Failed)다.
    Missing,
    // 살아 있는 텍스처다.
    Live
};

// 텍스처 칸 하나다(referencedTextures 순 + 런타임 칸). Live일 때만 handle·크기가 뜻이 있다. UI
// 텍스처는 2D뿐이다(크기 z는 1).
struct UiMaterialTextureInput {
    UiMaterialTextureKind kind = UiMaterialTextureKind::None;
    render::RenderHandle handle{};
    material::MaterialTextureExtent extent{};

    friend bool operator==(const UiMaterialTextureInput& left,
                           const UiMaterialTextureInput& right) noexcept {
        return left.kind == right.kind && left.handle == right.handle &&
               left.extent.x == right.extent.x && left.extent.y == right.extent.y &&
               left.extent.z == right.extent.z;
    }
};

// 표가 소유하는 파라미터 컬렉션의 기본값이다(material::MaterialCollectionValues의 깊은 복사).
struct UiMaterialCollectionValues {
    explicit UiMaterialCollectionValues(Allocator& allocator) noexcept : values(allocator) {
    }

    // 비면 컬렉션이 없는 자리다.
    AssetId collection;
    ContentHash layout;
    Array<Vec4> values;
};

// 표가 소유하는 머티리얼 자료(UiMaterialDesc의 깊은 복사)다. 게임 lane이 CreateMaterial 안에서
// 만들고 lane 작업으로 넘긴다(41.10절 b2 리뷰 1항 — 빌린 칸은 부르는 동안만).
struct ROCKS_UIRENDER_API UiMaterialSource {
    explicit UiMaterialSource(Allocator& allocator) noexcept
        : parameters(allocator), artifacts(allocator), formatArtifacts(allocator),
          collections(allocator) {
    }

    // desc의 parameters·artifacts·formatArtifacts·parameterCollections를 allocator로 깊게 복사한다.
    // 오류: parameterCollections가 비지 않았는데 수가 parameterCollectionCount와 다르면
    // InvalidArgument, 할당 실패.
    static Result<UiMaterialSource> TryCopy(const UiMaterialDesc& desc,
                                            Allocator& allocator) noexcept;

    Array<material::MaterialParameterInfo> parameters;
    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialFormatArtifact> formatArtifacts;
    // 비었거나 수가 parameterCollectionCount와 같다.
    Array<UiMaterialCollectionValues> collections;
    uint32 referencedTextureCount = 0;
    uint32 parameterCollectionCount = 0;
    uint32 referencedSparseVolumeTextureCount = 0;
    uint32 virtualTextureCount = 0;
    bool freezeTime = false;
};

// 판정 문맥이다(41.11절 5항). hook이 null이면 기본값을 쓴다.
struct UiMaterialContext {
    // 장치 셰이더 형식이다(artifact 고르기·UiMaterialPassShouldCompile — formatId 필수).
    shader::ShaderFormatFacts format;
    material::MaterialQualityLevel quality = material::MaterialQualityLevel::None;
    // Project 셰이더 집합이 있는가다(없으면 모든 머티리얼이 Skip(NoProjectSet)).
    bool hasProjectSet = false;
    void* user = nullptr;
    // Project 집합에 UI 묶음(UiMaterialVertex 순열 0, UiMaterialPixel 순열 0·1)이 모두 있는가다.
    // null이면 Incomplete다.
    bool (*bundleComplete)(void* user, uint64 bundleId) = nullptr;
    // 텍스처 렌더 handle 상태다. null이면 Ready다. Retire된 handle은 Retired, 표에 없는 handle은
    // Failed를 돌려줘야 한다(텍스처 칸 갱신을 놓친 행이 흰색으로 그려지지 않는다).
    render::RenderResourceState (*textureState)(void* user, render::RenderHandle texture) = nullptr;
};

// 표 안의 머티리얼 하나다.
struct UiMaterialRow {
    explicit UiMaterialRow(Allocator& allocator) noexcept
        : source(allocator), textures(allocator), constants(allocator) {
    }

    UiMaterialSource source;
    // 텍스처 칸이다(referencedTextures 순 + 런타임 칸).
    Array<UiMaterialTextureInput> textures;
    // 고른 artifact(source.artifacts 안 — 판정 문맥이 없거나 없으면 nullptr)다.
    const material::MaterialArtifact* artifact = nullptr;
    material::MaterialShaderTraitsFixed traits;
    material::MaterialRenderState state;
    // 셰이더 묶음 id(MaterialShaderBundleId(artifact.shaderSetId))다.
    uint64 bundleId = 0;
    // 상수 블록 float(floatVectors × 4)다.
    Array<float> constants;
    UiMaterialVerdict verdict = UiMaterialVerdict::Wait;
    UiMaterialReason reason = UiMaterialReason::NoContext;
    // 판정·원인·렌더 상태·상수·텍스처가 바뀔 때마다 오른다. 행을 다시 만들면(새 generation) 0부터
    // 다시 시작하므로 GPU 상태 키는 id(generation 포함)와 revision이다.
    uint64 revision = 0;
    // Warning을 남긴 원인 비트다(머티리얼마다 원인마다 한 번 — 41.4절 b3 3항).
    uint32 warnedReasons = 0;
};

// 고른 artifact의 컬렉션 slot(셰이더의 MaterialCollection<slot>)이 읽을 기본값이다. 컬렉션이 없거나
// 자리 배치가 쿠킹 때와 다르면 nullptr다(Docs/Design/MaterialSystem 9.10절).
ROCKS_UIRENDER_API const UiMaterialCollectionValues*
UiMaterialCollectionAt(const UiMaterialRow& row, uint32 slot) noexcept;

// 무엇으로 그리는가다(Renderer SectionMaterialChoice와 같은 뜻 — 마지막 칸만 다르다).
enum class UiMaterialChoice : uint8 {
    // 자기 머티리얼로 그린다.
    Own,
    // 대체 머티리얼(SetDefaultMaterial)로 그린다.
    Default,
    // 그리지 않고 기다린다.
    Wait,
    // 둘 다 그릴 수 없다 — tint 단색으로 그린다(렌더러가 원인 로그를 남긴다).
    Tint
};

// 자기 머티리얼(own — 표에 없으면 nullptr)과 대체 머티리얼(없으면 nullptr)로 고른다. own이 Draw면
// Own, Wait면 Wait다. own이 없거나 Skip이면 대체가 Draw일 때 Default, Wait일 때 Wait, 없거나
// Skip이면 판정 문맥이 없을 때(hasContext 거짓) Wait, 있을 때 Tint다.
ROCKS_UIRENDER_API UiMaterialChoice ChooseUiMaterial(const UiMaterialRow* own,
                                                     const UiMaterialRow* fallback,
                                                     bool hasContext) noexcept;

// 고른 결과의 이름이다(영어 — 로그).
ROCKS_UIRENDER_API const char* UiMaterialChoiceName(UiMaterialChoice choice) noexcept;

class ROCKS_UIRENDER_API UiMaterialTable {
public:
    explicit UiMaterialTable(Allocator& allocator) noexcept;

    UiMaterialTable(const UiMaterialTable&) = delete;
    UiMaterialTable& operator=(const UiMaterialTable&) = delete;

    // 판정 문맥을 바꾸고 모든 머티리얼을 다시 판정한다(null이면 문맥 없음 — 모두 Wait).
    void SetContext(const UiMaterialContext* context) noexcept;

    bool HasContext() const noexcept {
        return hasContext_;
    }

    // 판정 형식이다(문맥이 없으면 빈 형식 — 41.15절 b7b2 1항: 코드로 만든 desc가 장치 형식
    // artifact를 고르는 데 쓴다).
    const shader::ShaderFormatFacts& Format() const noexcept {
        return context_.format;
    }

    // 머티리얼을 넣고 판정한다. 쿠킹 데이터 손상은 오류가 아니라 Skip(Failed)이다. 같은 index에
    // 살아 있는 행보다 새 generation이면 옛 행을 놓고 대체한다(해제 작업을 놓친 경우 — Warning).
    // 오류: InvalidArgument(null id, textures 수 < referencedTextureCount), AlreadyExists(같은 id가
    // 살아 있음), StaleHandle(그 index의 지난 generation 미만), 행 할당 실패(표는 그대로), 텍스처
    // 칸 복사 실패(행은 Skip(Failed)로 남는다).
    Result<void> Create(UiMaterialId id, UiMaterialSource&& source,
                        Span<const UiMaterialTextureInput> textures) noexcept;

    // 파라미터 값(등록 표의 번호마다 — 키는 그대로, 41.12절 4항)과 텍스처 칸을 바꾸고 다시
    // 판정한다. 값 수는 등록 때 파라미터 수와 같아야 하고, 텍스처는 referencedTextureCount 칸
    // 이상이다. 오류: StaleHandle(살아 있지 않은 id), InvalidArgument(수), 할당 실패(머티리얼은
    // 그대로).
    Result<void> Update(UiMaterialId id, Span<const material::MaterialParameterValue> values,
                        Span<const UiMaterialTextureInput> textures) noexcept;

    // 텍스처 칸만 바꾼다(텍스처 크기 변경·해제 — 41.11절 4항). 오류는 Update와 같다.
    Result<void> UpdateTextures(UiMaterialId id,
                                Span<const UiMaterialTextureInput> textures) noexcept;

    // 모든 머티리얼을 지우고 generation 기록도 비운다(발급자 LaneUiRenderer가 사라질 때 — 새
    // 발급자가 generation 1부터 다시 쓴다).
    void Clear() noexcept;

    // 머티리얼을 지운다. 대체 머티리얼이면 대체도 지운다. 모르는 id는 무시한다.
    void Release(UiMaterialId id) noexcept;

    // 대체 머티리얼을 정한다(NoUiMaterial은 지운다). 오류: StaleHandle(살아 있지 않은 id).
    Result<void> SetDefault(UiMaterialId id) noexcept;

    UiMaterialId Default() const noexcept {
        return default_;
    }

    // 판정이 Wait인 머티리얼을 다시 판정한다(텍스처 Pending → Ready — 프레임마다 부른다).
    void RefreshWaiting() noexcept;

    // 살아 있는 머티리얼이다(없으면 nullptr).
    const UiMaterialRow* Find(UiMaterialId id) const noexcept;

    const UiMaterialRow* FindDefault() const noexcept {
        return Find(default_);
    }

    // 살아 있고 artifact를 고른 행 가운데 bundleId 셰이더 묶음을 쓰는 것이 있는가다(렌더러가 쓰지
    // 않는 묶음의 파이프라인을 놓는다 — 41.11절 10항).
    bool UsesBundle(uint64 bundleId) const noexcept;

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

private:
    bool IsLive(UiMaterialId id) const noexcept;
    Result<void> CopyTextures(UiMaterialRow& row,
                              Span<const UiMaterialTextureInput> textures) noexcept;
    // 머티리얼 하나를 다시 판정한다. texturesChanged면 판정·상수가 같아도 revision을 올린다.
    void Evaluate(uint32 index, bool texturesChanged = false) noexcept;
    // 원인마다 한 번 Warning을 남긴다(NoContext·PendingTexture·NoProjectSet·None은 남기지 않는다).
    void WarnOnce(uint32 index, UiMaterialReason reason, const char* detail) noexcept;

    Allocator* allocator_;
    UiMaterialContext context_;
    bool hasContext_ = false;
    Array<uint32> generations_;
    Array<bool> alive_;
    Array<UiMaterialRow> rows_;
    Array<material::MaterialTextureExtent> extents_;
    material::MaterialConstantWorkspace workspace_;
    uint32 liveCount_ = 0;
    UiMaterialId default_ = NoUiMaterial;
};

} // namespace rocks::ui
