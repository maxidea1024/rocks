#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>

namespace rocks::render {

class RenderMaterialTable;

// GPU 행이 없는 지형 component의 표시다(GpuScene NoGpuSceneRow와 같은 값).
inline constexpr uint32 NoTerrainGpuRow = NoGpuSceneRow;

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

    // 제거 → 추가 → 값 교체 순으로 적용하고 GPU 행이 없는 component의 행을 다시 잡는다(Reserve가
    // 성공한 뒤에만 부른다). 머티리얼 사용자는 materials에, GPU 행은 gpuScene에 잡고 놓는다. 값
    // 사본(머티리얼·LOD 머티리얼 번호·mip 높이 차)을 만들지 못하면 그 명령을 버리고 Error다.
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

    // desc가 렌더러 계약에 맞는지 본다(맞으면 null, 아니면 이유 문자열 — 영어 상수): 값이 유한하고,
    // subsection 배치가 UE 규칙(subsection 칸 수 2^n − 1 ≤ 255, subsection 수 1 또는 2, component
    // 칸 수 = subsection 칸 수 × subsection 수)이고, heightmap이 있고, lastLodIndex가 subsection
    // 정점 수의 LOD 범위 안이고, lodToMaterial 수가 lastLodIndex + 1이며 모두 머티리얼 목록 안을
    // 가리킨다. 머티리얼이 살아 있는지는 Apply가 본다.
    static const char* ValidateDesc(const TerrainRenderDesc& desc) noexcept;

private:
    struct Row {
        explicit Row(Allocator& allocator) noexcept
            : materials(allocator), lodToMaterial(allocator), mipToMipMaxDeltas(allocator) {
        }

        TerrainRenderDesc desc;
        Array<RenderMaterialId> materials;
        Array<uint8> lodToMaterial;
        Array<float> mipToMipMaxDeltas;
        uint32 generation = 0;
        uint32 gpuRow = NoTerrainGpuRow;
        // GPU 행 값 교체가 실패해 다음 Apply가 다시 올린다.
        bool gpuDirty = false;
        bool alive = false;
    };

    bool IsLive(RenderTerrainId id) const noexcept;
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

    Allocator* allocator_;
    Array<Row> rows_;
    uint32 liveCount_ = 0;
    uint32 waitingCount_ = 0;
    uint64 contractViolations_ = 0;
};

} // namespace rocks::render
