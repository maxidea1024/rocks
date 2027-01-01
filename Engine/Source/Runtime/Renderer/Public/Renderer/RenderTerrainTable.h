#pragma once

#include <Base/Types.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainEditorDisplays.h>
#include <Renderer/RowCustomPrimitiveData.h>
#include <Renderer/SceneParameterCollections.h>
#include <Renderer/TerrainMaterialPick.h>

namespace rocks::render {

// GPU 행이 없는 지형 component의 표시다(GpuScene NoGpuSceneRow와 같은 값).
inline constexpr uint32 NoTerrainGpuRow = NoGpuSceneRow;
// LOD 격자 칸이 없는(그리지 않는) 행의 표시다.
inline constexpr uint32 NoTerrainLodCell = NumericLimits<uint32>::Max();
// view LOD 블록 칸 수 상한이다(넘는 그룹은 그리지 않고 Error — 격자 좌표가 지나치게 흩어진
// 값을 막는다).
inline constexpr uint32 TerrainMaxLodCells = 1u << 24;

// LOD 그룹 격자 하나다(UE FLandscapeRenderSystem — LandscapeKey마다 Min·Size). 칸 번호 = offset +
// (y − min.y) × size.x + (x − min.x)다(45.2.7절).
struct TerrainLodGroup {
    uint64 key = 0;
    IntVec2 min;
    IntVec2 size;
    uint32 offset = 0;
};

// 장면 지형 테이블이다(Docs/Design/Renderer 45.2.3절 TNR1 — UE FScene의 지형 component proxy 등록
// 몫). decal 테이블(RenderDecalTable)과 같은 slot handle 규칙으로 SceneChangeList의 지형 제거 →
// 추가 → 값 교체를 적용한다. 추가한 component는 GPU Scene 바깥 행 하나를 잡고(45.2.3절), 머티리얼
// 사용자를 잡는다(같은 packet의 머티리얼 제거가 Busy — 인스턴스 section과 같다). 계약 위반
// 명령(죽은 id·오래된 generation·잘못된 값·살아 있지 않은 머티리얼)은 Error 로그 뒤 무시하고 센다.
// GPU 행이 모자라면 component는 테이블에 남고 행 없이 기다리며 Apply마다 다시 잡는다(Error 로그).
//
// 스레드: 렌더러 lane 전용이다.
//
// 예:
//   RenderTerrainTable table(allocator);
//   if (auto reserved = table.Reserve(changes); reserved) {
//       table.Apply(changes, materials, gpuScene);
//   }
//   for (uint32 row = 0; row < table.RowCount(); ++row) {
//       if (table.IsRowAlive(row)) { const TerrainRenderDesc& desc = table.Desc(row); }
//   }
class ROCKS_RENDERER_API RenderTerrainTable {
public:
    explicit RenderTerrainTable(Allocator& allocator) noexcept;

    RenderTerrainTable(const RenderTerrainTable&) = delete;
    RenderTerrainTable& operator=(const RenderTerrainTable&) = delete;

    // 추가 id의 행까지 용량을 확보한다(Apply 전에 부른다 — 실패는 OutOfMemory, 테이블은 그대로).
    Result<void> Reserve(const SceneChangeList& changes) noexcept;

    // 제거 → 추가 → 값 교체 → 편집 선택 표시 → custom primitive data → 편집 표시 순으로 적용하고
    // GPU 행이 없는 component의 행을 다시 잡는다(Reserve가 성공한 뒤에만 부른다). 머티리얼 사용자는
    // materials에, GPU 행은 gpuScene에 잡고 놓는다. 값 사본(머티리얼·LOD 머티리얼 번호·mip 높이
    // 차)을 만들지 못하면 그 명령을 버리고 Error다.
    void Apply(const SceneChangeList& changes, RenderMaterialTable& materials,
               GpuScene& gpuScene) noexcept;

    // 모든 component를 빼고 머티리얼 사용자를 놓는다(장면 제거 — GPU Scene도 함께 사라지므로 GPU
    // 행은 놓지 않는다).
    void Clear(RenderMaterialTable& materials) noexcept;

    uint32 RowCount() const noexcept {
        return static_cast<uint32>(rows_.Size());
    }

    bool IsRowAlive(uint32 row) const noexcept {
        return row < rows_.Size() && rows_[row].alive;
    }

    // 행의 값이다(Span은 테이블이 가진 사본을 가리킨다 — 다음 Apply까지 유효).
    const TerrainRenderDesc& Desc(uint32 row) const noexcept {
        return rows_[row].desc;
    }

    // 행의 GPU Scene 바깥 행이다(없으면 NoTerrainGpuRow).
    uint32 GpuRow(uint32 row) const noexcept {
        return rows_[row].gpuRow;
    }

    // 행 id의 generation이다(picking 결과가 지형 id를 만든다 — 45.2.13절).
    uint32 Generation(uint32 row) const noexcept {
        return rows_[row].generation;
    }

    // 행 값 revision이다(45.2.9절 — 추가·값 교체마다 테이블 전체 counter에서 새 값을 받는다. 제거·
    // 재추가에도 앞 값으로 돌아가지 않는다). 가상 텍스처의 편집만 실은 교체는 올리지 않는다. 그림자
    // 캐시 서명이 읽는다.
    uint64 Revision(uint32 row) const noexcept {
        return rows_[row].revision;
    }

    // 행의 custom primitive data의 해시다(값이 없으면 0). 값이 바뀌어도 Revision은 그대로이므로,
    // 값을 읽는 머티리얼로 그린 것을 간직하는 쪽(그림자, 가상 텍스처, voxel)이 이것도 견준다.
    uint64 CustomPrimitiveDataHash(uint32 row) const noexcept {
        return rows_[row].customPrimitiveData.Hash();
    }

    // 장면의 파라미터 컬렉션 값이다(장면이 만들 때 준다 — 이 테이블보다 오래 산다). null이면
    // MaterialRevision이 머티리얼의 번호 그대로다.
    void SetParameterCollections(const SceneParameterCollections* collections) noexcept {
        collections_ = collections;
    }

    // 머티리얼의 번호 revision에, 이 장면에서 그 머티리얼이 읽는 컬렉션 값의 번호를 섞는다
    // (MaterialSystem 9.9절). 머티리얼로 그린 것을 간직하는 쪽이 견준다.
    uint64 MaterialRevision(const RenderMaterial& material, uint64 revision) const noexcept {
        return collections_ != nullptr ? collections_->MixRevision(material, revision) : revision;
    }

    // 게임이 보낸 visibleInMainPass와 castShadow다(RenderInstanceVisible과
    // RenderInstanceCastShadow). Desc의 것은 SetMainPass가 정한 값이다.
    uint32 SentFlags(uint32 row) const noexcept {
        return rows_[row].sentFlags;
    }

    // 주 pass와 그림자에 실제로 그릴지 정한다. 가상 텍스처에만 그리는 component를 뺄 때
    // 쓴다(Docs/Design/VirtualTexture 8.2절). 다음 값 교체까지 Desc가 이 값을 준다. 값이 달라졌으면
    // 행의 revision을 올리고 참이다. row는 살아 있어야 한다.
    bool SetMainPass(uint32 row, bool visible, bool castShadow) noexcept;

    // 추가, 제거, 값 교체를 받아들였거나 LOD 격자를 다시 만든 적용마다 오른다. 편집 표시와 Polyte
    // 메시만 바뀐 적용에서는 그대로다.
    uint64 ChangeCount() const noexcept {
        return changeCount_;
    }

    // 머티리얼이 바뀌었다고 알린다. 다음 UpdateWorldOffsets가 다시 본다.
    void MarkMaterialsChanged() noexcept {
        worldOffsetsDirty_ = true;
    }

    // 행마다 머티리얼의 최대 WPO 변위를 구해 GPU 행에 적고, 모양이 달라지는지도
    // 구한다(Docs/Design/VirtualShadows 5.5절). 프레임마다 머티리얼과 지형을 적용한 뒤,
    // GpuScene::Update 앞에 부른다. 바뀐 것이 없으면 무동작이다.
    void UpdateWorldOffsets(const RenderMaterialTable& materials, GpuScene& gpuScene) noexcept;

    // 정점을 옮기는 머티리얼이 하나라도 있는가다. 값은 마지막 UpdateWorldOffsets의 것이다.
    bool WorldOffsetActive(uint32 row) const noexcept {
        return rows_[row].worldOffsetActive;
    }

    // 지형이 그대로여도 프레임마다 그림자가 달라질 수 있는가다: 정점을 옮기는 머티리얼이나 화소의
    // 모양이 달라지는 머티리얼(MaterialShaderTraits::animatesPixelShape)이 하나라도 있다. 값은
    // 마지막 UpdateWorldOffsets의 것이다. 지형이 고른 캐시 방식(TerrainRenderDesc의
    // shadowCacheBehavior)이 Auto가 아니면 그 방식이 답을 정한다: Always는 늘 참, 나머지는
    // 거짓이다.
    bool ShapeChanges(uint32 row) const noexcept {
        const RenderShadowCacheBehavior behavior = rows_[row].desc.shadowCacheBehavior;
        return behavior == RenderShadowCacheBehavior::Auto
                   ? rows_[row].worldOffsetActive || rows_[row].animatesPixelShape
                   : behavior == RenderShadowCacheBehavior::Always;
    }

    // 정점이 옮겨지는 최대 거리(cm)다. 옮기지 않거나, 최대 변위를 주지 않은 머티리얼이 있으면
    // 0이다.
    float WorldOffsetExtent(uint32 row) const noexcept {
        return rows_[row].worldOffsetExtent;
    }

    // 정점이 얼마나 옮겨지는지 모르는가다. 상자로 가려 빼면 안 된다.
    bool HasUnboundedWorldOffset(uint32 row) const noexcept {
        return rows_[row].worldOffsetActive && rows_[row].worldOffsetExtent <= 0.0f;
    }

    // local → world 행렬식이 음수인가다(감김이 뒤집혀 cull이 Front다 — 메시와 같다).
    bool NegativeDeterminant(uint32 row) const noexcept {
        return rows_[row].negativeDeterminant;
    }

    // 살아 있는 행의 LOD 하나에 쓸 머티리얼을 고른다(45.2.9절 TNR1b3). own은
    // materials[lodToMaterial[lod]]다. null, 표면·Volume이 아닌 영역(decal 등),
    // Terrain 셰이더가 없는 머티리얼은 엔진 기본이고 고르기는 ChooseSectionMaterial(24.6절)이다.
    // 고른 머티리얼을 어느 pass에 그릴지는 받은 쪽이 traits로 나눈다(45.2.12절 TNR1d2 —
    // 불투명·마스크, 투명, 물, Volume). 대체·대기·기본 없음 로그는 행·목록 번호마다 선택이 바뀔 때
    // 한 번이다(값 교체로 목록이 바뀌면 처음부터). lod는 lastLodIndex 이하다.
    //
    // 스레드: 렌더러 lane 전용이다(로그 기억을 바꾼다).
    TerrainMaterialPick ChooseMaterial(uint32 row, uint32 lod,
                                       const RenderMaterialTable& materials) const noexcept;

    // 행의 편집 표시다(45.2.14절 TNR5). editor view를 그리는 쪽만 읽는다.
    const RenderTerrainEditorDisplays& EditorDisplays() const noexcept {
        return editorDisplays_;
    }

    RenderTerrainId IdOf(uint32 row) const noexcept {
        return RenderTerrainId{SlotHandle{row, rows_[row].generation}};
    }

    const TerrainRenderDesc* Find(RenderTerrainId id) const noexcept;

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    // GPU 행을 기다리는 component 수다.
    uint32 WaitingCount() const noexcept {
        return waitingCount_;
    }

    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

    // LOD 그룹(키 오름차순)과 view LOD 블록 칸 수다(45.2.7절 — Apply 끝에 다시 만든다).
    Span<const TerrainLodGroup> LodGroups() const noexcept {
        return lodGroups_.View();
    }

    uint32 LodCellCount() const noexcept {
        return lodCellCount_;
    }

    // 행의 LOD 격자 칸이다(그리지 않으면 NoTerrainLodCell — 죽은 행, 같은 칸의 뒤 행, 칸 상한을
    // 넘은 그룹).
    uint32 LodCell(uint32 row) const noexcept {
        return row < lodCells_.Size() ? lodCells_[row] : NoTerrainLodCell;
    }

    // 행의 LOD 그룹 번호다(LodCell이 NoTerrainLodCell이면 뜻 없음).
    uint32 LodGroupOf(uint32 row) const noexcept {
        return row < lodGroupOf_.Size() ? lodGroupOf_[row] : 0u;
    }

    // desc가 렌더러 계약에 맞는지 본다(맞으면 null, 아니면 이유 문자열 — 영어 상수): 값이 유한하고,
    // subsection 배치가 UE 규칙(subsection 칸 수 7·15·31·63·127·255, subsection 수 1 또는 2,
    // component 칸 수 = subsection 칸 수 × subsection 수)이고, 격자 좌표·시작 칸이 ±2^24 안이고,
    // heightmap이 있고, lastLodIndex가 subsection 정점 수의 LOD 범위 안이고, 강제 LOD는 없거나
    // lastLodIndex와 같고(UE가 강제 LOD를 마지막 LOD로 둔다), LOD 화면 크기가 UE 불변식(LOD0² >
    // LOD1², 분포² > 1)을 지키고, lodToMaterial 수가 lastLodIndex + 1이며 모두 머티리얼 목록 안을
    // 가리킨다. 가상 텍스처의 값도 범위 안이다. 머티리얼이 살아 있는지는 Apply가 본다.
    static const char* ValidateDesc(const TerrainRenderDesc& desc) noexcept;

private:
    const SceneParameterCollections* collections_ = nullptr;
    // 행·머티리얼 목록 번호마다 직전 고르기다(로그를 바뀔 때 한 번만 낸다 — 메시 section 상태와
    // 같다).
    struct MaterialState {
        RenderMaterialVerdict verdict = RenderMaterialVerdict::Skip;
        RenderMaterialReason reason = RenderMaterialReason::NoMaterial;
        SectionMaterialChoice choice = SectionMaterialChoice::Wait;
        // 고른 것이 하늘 머티리얼이라 그리지 않는지다.
        bool isSky = false;
    };

    struct Row {
        explicit Row(Allocator& allocator) noexcept
            : materials(allocator), lodToMaterial(allocator), mipToMipMaxDeltas(allocator),
              heightBlocks(allocator), virtualTextures(allocator), choices(allocator) {
        }

        TerrainRenderDesc desc;
        Array<RenderMaterialId> materials;
        Array<uint8> lodToMaterial;
        Array<float> mipToMipMaxDeltas;
        Array<Vec2> heightBlocks;
        Array<RenderVirtualTextureId> virtualTextures;
        // 목록 번호마다(끝 칸은 구멍 머티리얼) 직전 고르기다(ChooseMaterial — const에서 바꾼다).
        mutable Array<MaterialState> choices;
        // 지형은 이전 변환도 지금 것이므로 이전 값도 지금 값이다.
        RowCustomPrimitiveData customPrimitiveData;
        uint64 revision = 0;
        uint32 generation = 0;
        uint32 sentFlags = 0;
        bool negativeDeterminant = false;
        bool worldOffsetActive = false;
        float worldOffsetExtent = 0.0f;
        bool animatesPixelShape = false;
        uint32 gpuRow = NoTerrainGpuRow;
        // GPU 행 값 교체가 실패해 다음 Apply가 다시 올린다.
        bool gpuDirty = false;
        // 같은 LOD 칸 Error를 이미 냈다(칸을 얻으면 지운다 — Error는 겹치는 동안 한 번).
        bool sharedCellReported = false;
        bool alive = false;
    };

    bool IsLive(RenderTerrainId id) const noexcept;
    // 편집 표시 하나를 적용한다. 계약에 어긋나면 앞 표시가 남고, 할당하지 못하면 앞 표시도 없앤다.
    void ApplyEditorDisplay(const RenderTerrainEditorDisplayUpdate& update,
                            RenderMaterialTable& materials) noexcept;
    void Violation(const char* command, RenderTerrainId id, const char* reason) noexcept;
    // 머티리얼이 모두 살아 있는가(null은 허용)다.
    static bool MaterialsLive(const TerrainRenderDesc& desc,
                              const RenderMaterialTable& materials) noexcept;
    static void AddUsers(const TerrainRenderDesc& desc, RenderMaterialTable& materials) noexcept;
    static void RemoveUsers(const TerrainRenderDesc& desc, RenderMaterialTable& materials) noexcept;
    // desc를 행 사본으로 옮긴다(Span을 행 배열로 다시 가리킨다). 실패면 행은 그대로다.
    static Result<void> CopyDesc(Row& row, const TerrainRenderDesc& desc) noexcept;
    // 행의 GPU 행을 잡거나 바꾼다(모자라면 NoTerrainGpuRow로 기다린다).
    static void SyncGpuRow(Row& row, GpuScene& gpuScene) noexcept;
    // LOD 그룹·칸을 다시 만든다. 할당 실패면 그룹을 비우고(그리지 않는다) Error, 다음 Apply가 다시
    // 만든다.
    void RebuildLodGroups() noexcept;

    Allocator* allocator_;
    Array<Row> rows_;
    uint32 liveCount_ = 0;
    uint32 waitingCount_ = 0;
    // 마지막으로 Error에 쓴 값이다(수가 바뀔 때만 다시 알린다).
    uint32 reportedWaitingCount_ = 0;
    uint64 contractViolations_ = 0;
    Array<TerrainLodGroup> lodGroups_;
    // 행마다 칸·그룹 번호다(RebuildLodGroups가 rows_ 크기로 맞춘다).
    Array<uint32> lodCells_;
    Array<uint32> lodGroupOf_;
    uint32 lodCellCount_ = 0;
    bool lodGroupsDirty_ = false;
    bool worldOffsetsDirty_ = false;
    // 행 값 revision counter다(Revision).
    uint64 revisionCounter_ = 0;
    uint64 changeCount_ = 0;
    RenderTerrainEditorDisplays editorDisplays_;
};

} // namespace rocks::render
