#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderTerrainVirtualTexture.h>
#include <Renderer/VirtualTexturePrimitives.h>

namespace rocks::render {

class RenderMaterialTable;
class RenderTerrainTable;
class RenderVirtualTextureVolumeTable;
struct SceneChangeList;
struct TerrainRenderDesc;

// 런타임 가상 텍스처에 그리는 지형 component의 표다(Docs/Design/VirtualTexture 8.2절과 8.3절).
// RenderScene이 갖고, 행 번호는 RenderTerrainTable의 것이다. 주 pass에서 뺄 component를 정하고,
// 그림이 바뀐 범위를 모은다. 지형은 추가하고 빼는 대신 값을 그 자리에서 바꾸고, 붓이 고친 자리를 값
// 교체에 함께 싣는다.
//
// 사용 예(적용마다 — RenderScene이 부른다):
//   if (auto reserved = virtualTextures.Reserve(changes, table.RowCount()); reserved) {
//       table.Apply(changes, materials, gpuScene);
//       virtualTextures.Apply(changes, table);
//   }
//   virtualTextures.UpdateMainPass(volumes, enabled, shown, table);
//   virtualTextures.CollectDamage(table, materials, volumes);
//   runtimeTextures.Invalidate(scene, virtualTextures.Damage(), gpu, frame);
//
// 스레드: 렌더러 lane 전용이다.
class ROCKS_RENDERER_API RenderTerrainVirtualTextures {
public:
    explicit RenderTerrainVirtualTextures(Allocator& allocator) noexcept;

    RenderTerrainVirtualTextures(const RenderTerrainVirtualTextures&) = delete;
    RenderTerrainVirtualTextures& operator=(const RenderTerrainVirtualTextures&) = delete;

    // changes가 쓸 자리를 잡는다. rowCount는 table.Reserve 뒤의 지형 행 수다. 오류: 할당 실패.
    Result<void> Reserve(const SceneChangeList& changes, usize rowCount) noexcept;

    // table이 changes를 적용한 뒤에 부른다. table이 거절한 명령은 여기서도 아무 일도 하지 않는다.
    void Apply(const SceneChangeList& changes, const RenderTerrainTable& table) noexcept;

    // 머티리얼의 판이나 상태가 바뀌었을 수 있다. 다음 CollectDamage가 모든 행을 다시 본다.
    void MarkMaterialsChanged() noexcept {
        settlesAll_ = true;
    }

    // 직전 프레임의 지형 자료가 장치의 상한을 넘어 지형을 그리지 못했는가다. 그런 지형은
    // 페이지에서도 사라진다.
    void SetOverLimit(bool overLimit) noexcept;

    // 주 pass에서 뺄 component를 다시 정해 table에 적는다. enabled와 shown은
    // VirtualTexturePrimitives::Update의 것이다. table의 값이 바뀌었으면 참이다.
    bool UpdateMainPass(const RenderVirtualTextureVolumeTable& volumes, bool enabled, bool shown,
                        RenderTerrainTable& table) noexcept;

    // 이번 적용에서 그림이 바뀐 범위를 Damage에 모은다. UpdateMainPass와 머티리얼 변화의 적용 뒤에
    // 부른다.
    void CollectDamage(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                       const RenderVirtualTextureVolumeTable& volumes) noexcept;

    // Rows에 있는 row를 지금 페이지에 그리는가다. 게임이 숨긴 것과 LOD 격자의 칸을 잃은 것은 그리지
    // 않는다. 주 pass에서 뺀 것은 그린다.
    bool Draws(uint32 row, const RenderTerrainTable& table) const noexcept;

    const VirtualTexturePrimitives& Rows() const noexcept {
        return rows_;
    }

    // 다시 그려야 하는 범위다. 쓰는 쪽이 비운다.
    VirtualTextureDamage& Damage() noexcept {
        return rows_.Damage();
    }

    const VirtualTextureDamage& Damage() const noexcept {
        return rows_.Damage();
    }

    void Clear() noexcept;

private:
    struct Row {
        // 이 값을 받은 지형 행의 generation이다.
        uint32 generation = 0;
        // 마지막으로 본 component 공간의 높이 범위다. 높이를 고치면 옛 표면도 볼륨 안에 있었을 수
        // 있다.
        double lowest = 0.0;
        double highest = 0.0;
        // 아직 Damage에 넣지 않은 고친 자리다.
        RenderTerrainVirtualTextureEdit edit;
    };

    // table의 지금 값에 맞춘다.
    void SyncRow(uint32 row, const RenderTerrainTable& table) noexcept;

    VirtualTexturePrimitives rows_;
    Array<Row> states_;
    // 마지막으로 본 table의 ChangeCount다.
    uint64 tableChange_ = 0;
    bool settlesAll_ = false;
    bool overLimit_ = false;
};

} // namespace rocks::render
