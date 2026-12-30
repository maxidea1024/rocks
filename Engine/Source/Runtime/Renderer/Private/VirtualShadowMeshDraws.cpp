#include <Renderer/VirtualShadowMeshDraws.h>

#include <RenderData/SceneChangeList.h>
#include <Renderer/ParticleDrawTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/TerrainDraws.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowMapList.h>

namespace rocks::render {

namespace virtual_shadow_mesh_draws {

// rows(row 오름차순, 같은 row 없음)에서 row의 자리다. 반드시 있다.
usize FindRow(Span<const ShadowRowDraws> rows, uint32 row) noexcept {
    usize first = 0;
    usize last = rows.Size();
    while (last - first > 1) {
        const usize middle = first + (last - first) / 2;
        if (rows[middle].row <= row) {
            first = middle;
        } else {
            last = middle;
        }
    }

    return first;
}

// 화면마다 그리기가 다른 물체인가다.
bool DependsOnView(const RenderScene& scene, uint32 row, bool terrain) noexcept {
    return terrain || scene.Kind(row) == RenderInstanceKind::Particles;
}

bool IsBefore(const VirtualShadowViewRow& left, const VirtualShadowViewRow& right) noexcept {
    if (left.view != right.view) {
        return left.view < right.view;
    }

    return left.terrain != right.terrain ? right.terrain : left.row < right.row;
}

// rows(오름차순, 같은 것 없음)에서 key의 자리다. 반드시 있다.
usize FindViewRow(Span<const VirtualShadowViewRow> rows, const VirtualShadowViewRow& key) noexcept {
    usize first = 0;
    usize last = rows.Size();
    while (last - first > 1) {
        const usize middle = first + (last - first) / 2;
        if (IsBefore(key, rows[middle])) {
            last = middle;
        } else {
            first = middle;
        }
    }

    return first;
}

} // namespace virtual_shadow_mesh_draws

VirtualShadowMeshDraws::VirtualShadowMeshDraws(Allocator& allocator) noexcept
    : allocator_(&allocator), draws_(allocator), lists_(allocator), candidates_(allocator),
      lights_(allocator), cameras_(allocator), parts_(allocator), rows_(allocator),
      viewRows_(allocator) {
}

void VirtualShadowMeshDraws::Begin(const Vec3d& camera) noexcept {
    camera_ = camera;
    draws_.Clear();
    lists_.Clear();
    candidates_.Clear();
    lights_.Clear();
    cameras_.Clear();
    parts_.Clear();
    rows_.Clear();
    viewRows_.Clear();
}

Result<void> VirtualShadowMeshDraws::AddLight(const VirtualShadowMapList& maps, uint32 light,
                                              uint32 view, Span<const RenderViewResult> cameras,
                                              const VirtualShadowCasters& casters) noexcept {
    if (casters.MeshRows().IsEmpty() && casters.TerrainRows().IsEmpty()) {
        return Result<void>::Success();
    }

    const uint32 number = static_cast<uint32>(lights_.Size());
    const uint32 first = static_cast<uint32>(candidates_.Size());
    VirtualShadowMeshLight entry;
    entry.firstMap = maps.FirstMap(light);
    entry.firstCamera = static_cast<uint32>(cameras_.Size());
    entry.cameraCount = static_cast<uint32>(cameras.Size());
    for (const RenderViewResult& camera : cameras) {
        const Vec3d offset = camera.view.cameraLocation - camera_;
        if (auto pushed = cameras_.TryPushBack(shader::ShaderFloat3{static_cast<float>(offset.x),
                                                                    static_cast<float>(offset.y),
                                                                    static_cast<float>(offset.z)});
            !pushed) {
            return pushed;
        }
    }

    if (auto pushed = lights_.TryPushBack(entry); !pushed) {
        return pushed;
    }

    if (auto reserved = candidates_.TryEnsureCapacity(
            candidates_.Size() + casters.MeshCasters().Size() + casters.TerrainRows().Size());
        !reserved) {
        return reserved;
    }

    for (const VirtualShadowCaster& caster : casters.MeshCasters()) {
        (void)candidates_.TryPushBack(
            VirtualShadowMeshCandidate{caster.row, number, caster.maps, 0, 0});
    }

    for (const VirtualShadowMeshRow& row : casters.MeshRows()) {
        if (auto pushed = parts_.TryPushBack(
                Part{row.row, view, false, first + row.first, row.upright, row.mirrored});
            !pushed) {
            return pushed;
        }
    }

    for (const VirtualShadowTerrainRow& row : casters.TerrainRows()) {
        const uint32 candidate = static_cast<uint32>(candidates_.Size());
        (void)candidates_.TryPushBack(
            VirtualShadowMeshCandidate{row.caster.row, number, row.caster.maps, 0, 0});
        if (auto pushed = parts_.TryPushBack(Part{row.row, view, true, candidate, 1, 0}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 여러 광원에 드는 메시의 행을 하나로 모아 그리기를 묶는다.
Result<void> VirtualShadowMeshDraws::BuildRows(const RenderScene& scene) noexcept {
    using namespace virtual_shadow_mesh_draws;
    for (const Part& part : parts_) {
        if (DependsOnView(scene, part.row, part.terrain)) {
            continue;
        }

        ShadowRowDraws row;
        row.row = part.row;
        row.upright = part.upright;
        row.mirrored = part.mirrored;
        if (auto pushed = rows_.TryPushBack(row); !pushed) {
            return pushed;
        }
    }

    rows_.Sort([](const ShadowRowDraws& left, const ShadowRowDraws& right) noexcept {
        return left.row < right.row;
    });
    usize count = 0;
    for (usize index = 0; index < rows_.Size(); ++index) {
        if (count != 0 && rows_[index].row == rows_[count - 1].row) {
            rows_[count - 1].upright += rows_[index].upright;
            rows_[count - 1].mirrored += rows_[index].mirrored;
        } else {
            rows_[count++] = rows_[index];
        }
    }

    (void)rows_.TryResize(count);
    return BuildShadowRowDraws(scene, Span<ShadowRowDraws>(rows_.Data(), rows_.Size()), *allocator_,
                               draws_, lists_);
}

Result<ElementRange>
VirtualShadowMeshDraws::AppendTerrainDraw(const RenderScene& scene,
                                          const VirtualShadowViewSources& sources,
                                          const VirtualShadowViewRow& row) noexcept {
    const RenderTerrainTable& table = scene.Terrains();
    const Span<const float> lods = sources.views[row.view].terrainLods.View();
    const uint32 cell = table.LodCell(row.row);
    ElementRange range;
    range.first = static_cast<uint32>(lists_.Size());
    TerrainDrawItem item;
    if (sources.materials == nullptr || cell >= lods.Size() ||
        !ChooseTerrainShadowItem(table, *sources.materials, row.row, lods[cell], item)) {
        return Result<ElementRange>::Success(range);
    }

    InstanceBatch batch;
    batch.pass = item.pass;
    batch.cull = item.cull;
    batch.material = item.material;
    batch.terrainRow = item.row;
    batch.terrainLod = item.lod;
    batch.terrainLodBlock = row.view;
    auto pushed = lists_.TryPushBack(static_cast<uint32>(draws_.Size()));
    if (pushed) {
        pushed = draws_.TryPushBack(batch);
    }

    if (!pushed) {
        return Result<ElementRange>::Failure(pushed.Error());
    }

    range.count = 1;
    return Result<ElementRange>::Success(range);
}

// 지형과 입자의 그리기를 (화면, 물체)마다 한 번 만든다. 여러 광원이 함께 쓴다.
Result<void>
VirtualShadowMeshDraws::BuildViewRows(const RenderScene& scene,
                                      const VirtualShadowViewSources& sources) noexcept {
    using namespace virtual_shadow_mesh_draws;
    for (const Part& part : parts_) {
        if (!DependsOnView(scene, part.row, part.terrain)) {
            continue;
        }

        if (auto pushed = viewRows_.TryPushBack(
                VirtualShadowViewRow{part.view, part.terrain, part.row, ElementRange{}});
            !pushed) {
            return pushed;
        }
    }

    viewRows_.Sort(&IsBefore);
    usize count = 0;
    for (usize index = 0; index < viewRows_.Size(); ++index) {
        if (count == 0 || IsBefore(viewRows_[count - 1], viewRows_[index])) {
            viewRows_[count++] = viewRows_[index];
        }
    }

    (void)viewRows_.TryResize(count);
    for (VirtualShadowViewRow& row : viewRows_) {
        if (row.view >= sources.views.Size() || (!row.terrain && sources.particles == nullptr)) {
            continue;
        }

        if (!row.terrain) {
            // 같은 화면이면 앞의 목록을 그대로 쓴다.
            sources.particles->BeginView(ShadowParticleSortView(sources.views[row.view].view));
        }

        auto range = row.terrain ? AppendTerrainDraw(scene, sources, row)
                                 : AppendParticleShadowDraws(scene, *sources.particles, row.row,
                                                             draws_, lists_);
        if (!range) {
            return Result<void>::Failure(range.Error());
        }

        row.draws = range.Value();
    }

    return Result<void>::Success();
}

Result<void> VirtualShadowMeshDraws::Finish(const RenderScene& scene,
                                            const VirtualShadowViewSources& sources) noexcept {
    using namespace virtual_shadow_mesh_draws;
    if (parts_.IsEmpty()) {
        return Result<void>::Success();
    }

    Result<void> built = BuildRows(scene);
    if (built) {
        built = BuildViewRows(scene, sources);
    }

    if (!built) {
        Begin(camera_);
        return built;
    }

    // 목록이 빈 인스턴스를 빼며 앞으로 당긴다. parts_의 구간은 이어져 있고 차례대로다.
    usize kept = 0;
    for (const Part& part : parts_) {
        ElementRange upright;
        ElementRange mirrored;
        if (DependsOnView(scene, part.row, part.terrain)) {
            const VirtualShadowViewRow key{part.view, part.terrain, part.row, ElementRange{}};
            upright = viewRows_[FindViewRow(viewRows_.View(), key)].draws;
        } else {
            const ShadowRowDraws& row = rows_[FindRow(rows_.View(), part.row)];
            upright = row.uprightDraws;
            mirrored = row.mirroredDraws;
        }

        for (uint32 index = 0; index < part.upright + part.mirrored; ++index) {
            const ElementRange& list = index < part.upright ? upright : mirrored;
            if (list.count == 0) {
                continue;
            }

            VirtualShadowMeshCandidate candidate = candidates_[part.first + index];
            candidate.firstDraw = list.first;
            candidate.drawCount = list.count;
            candidates_[kept++] = candidate;
        }
    }

    (void)candidates_.TryResize(kept);
    return Result<void>::Success();
}

} // namespace rocks::render
