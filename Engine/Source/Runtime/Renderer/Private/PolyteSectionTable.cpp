#include <Renderer/PolyteSectionTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/PolytePageStreaming.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>
#include <Shared/PolyteVisibilityLayout.h>

namespace rocks::render {

namespace polyte_section_table_file {

// 이 행이 가져야 할 줄 수다. 지금 대체 메시로 그리는 행도 줄을 가져서 자리가 바뀌지 않는다.
uint32 WantedCount(const RenderScene& scene, uint32 row, const RenderMeshTable& meshes) noexcept {
    if (!scene.IsRowAlive(row) || scene.Kind(row) != RenderInstanceKind::StaticMesh) {
        return 0;
    }

    const RenderMesh* mesh = meshes.Find(scene.Mesh(row));
    return mesh != nullptr && mesh->polyteRow != NoPolyteMesh
               ? static_cast<uint32>(scene.SectionMaterials(row).Size())
               : 0;
}

// 머티리얼 셰이더가 깊이나 velocity를 정하는 pass다(래스터 bin이 필요하다 — PYD23).
bool NeedsMaterialRaster(MeshPass pass) noexcept {
    return pass == MeshPass::MaterialDepth || pass == MeshPass::MaterialVelocity ||
           pass == MeshPass::MotionVectorOffset;
}

} // namespace polyte_section_table_file

using namespace polyte_section_table_file;

PolyteSectionTable::PolyteSectionTable(Allocator& allocator, uint32 capacity) noexcept
    : rows_(allocator), states_(allocator), scratch_(allocator),
      ranges_(allocator, math::Min(capacity, PolyteSectionCapacity)), dirty_(allocator) {
}

Result<void> PolyteSectionTable::Update(const RenderScene& scene,
                                        const RenderMeshTable& meshes) noexcept {
    if (rows_.Size() < scene.RowCount()) {
        if (auto resized = rows_.TryResize(scene.RowCount()); !resized) {
            return resized;
        }
    }

    for (const uint32 sceneRow : scene.ChangedSectionRows()) {
        Row& row = rows_[sceneRow];
        const uint32 count = WantedCount(scene, sceneRow, meshes);
        if (row.count != count) {
            if (auto resized = Resize(row, count); !resized) {
                return resized;
            }
        }

        if (row.count != 0) {
            if (auto written = WriteStates(scene, sceneRow, row); !written) {
                return written;
            }
        }
    }

    return dirty_.BuildRanges(static_cast<uint32>(states_.Size()));
}

Result<void> PolyteSectionTable::Resize(Row& row, uint32 count) noexcept {
    if (row.count != 0) {
        ranges_.Free(row.first, row.count);
    }

    const bool overflowed = row.overflowed;
    row = {};
    if (count == 0) {
        return Result<void>::Success();
    }

    auto first = ranges_.Allocate(count);
    if (!first) {
        if (first.Error() != ErrorCode::CapacityExceeded) {
            return Result<void>::Failure(first.Error());
        }

        row.overflowed = true;
        if (!overflowReported_) {
            overflowReported_ = true;
            Log::Warning(LogRenderer,
                         "The Polyte section table is full; further Polyte instances are drawn "
                         "with their fallback meshes (reported once)");
        }

        return Result<void>::Success();
    }

    if (states_.Size() < ranges_.Size()) {
        if (auto resized = states_.TryResize(ranges_.Size()); !resized) {
            ranges_.Free(first.Value(), count);
            return resized;
        }
    }

    row.first = first.Value();
    row.count = count;
    recovered_ = recovered_ || overflowed;
    return Result<void>::Success();
}

Result<void> PolyteSectionTable::WriteStates(const RenderScene& scene, uint32 sceneRow,
                                             Row& row) noexcept {
    scratch_.Clear();
    if (auto resized = scratch_.TryResize(row.count); !resized) {
        return resized;
    }

    row.drawable = true;
    for (const DrawItemKey& item : scene.DrawItems(sceneRow)) {
        if (item.pass == MeshPass::BasePass && item.cull == graphics::CullMode::None) {
            scratch_[item.section] |= polyte_layout::PolyteSectionTwoSided;
        } else if (item.pass == MeshPass::Velocity && !item.material.IsNull()) {
            // 위치 전용 velocity 항목이 머티리얼을 갖는 것은 화소 애니메이션뿐이다.
            scratch_[item.section] |= polyte_layout::PolyteSectionPixelAnimation;
        } else if (NeedsMaterialRaster(item.pass)) {
            row.drawable = false;
        }
    }

    for (uint32 section = 0; section < row.count; ++section) {
        const uint32 element = row.first + section;
        if (states_[element] == scratch_[section]) {
            continue;
        }

        // 표시가 실패하면 값도 그대로 두어 다음에 다시 바뀐 것으로 본다.
        if (auto marked = dirty_.Mark(element); !marked) {
            return marked;
        }

        states_[element] = scratch_[section];
    }

    return Result<void>::Success();
}

uint32 PolyteSectionTable::StartOf(uint32 sceneRow) const noexcept {
    return sceneRow < rows_.Size() && rows_[sceneRow].count != 0 ? rows_[sceneRow].first + 1u : 0u;
}

bool PolyteSectionTable::IsDrawable(uint32 sceneRow) const noexcept {
    return sceneRow < rows_.Size() && rows_[sceneRow].count != 0 && rows_[sceneRow].drawable;
}

} // namespace rocks::render
