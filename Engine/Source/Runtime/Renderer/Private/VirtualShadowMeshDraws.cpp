#include <Renderer/VirtualShadowMeshDraws.h>

#include <Core/Algorithms.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderInstanceLods.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/InstanceLodSelection.h>
#include <Renderer/ParticleDrawTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/TerrainDraws.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Shared/PolyteCullLayout.h>

namespace rocks::render {

namespace virtual_shadow_mesh_draws {

// rows((행, LOD)의 오름차순)에서 row의 첫 자리다. 반드시 있다.
usize FindRow(Span<const ShadowRowDraws> rows, uint32 row) noexcept {
    return algo::LowerBound(rows, row, [](const ShadowRowDraws& entry, uint32 wanted) noexcept {
        return entry.row < wanted;
    });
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

VirtualShadowMeshDraws::VirtualShadowMeshDraws(Allocator& allocator, uint32 maxRuns) noexcept
    : allocator_(&allocator), draws_(allocator), lists_(allocator), runs_(allocator, maxRuns),
      groups_(allocator), lights_(allocator), cameras_(allocator), parts_(allocator),
      slots_(allocator), rows_(allocator), viewRows_(allocator) {
}

void VirtualShadowMeshDraws::Begin(const Vec3d& camera) noexcept {
    camera_ = camera;
    draws_.Clear();
    lists_.Clear();
    runs_.Clear();
    groups_.Clear();
    lights_.Clear();
    cameras_.Clear();
    parts_.Clear();
    slots_.Clear();
    rows_.Clear();
    viewRows_.Clear();
    overflowed_ = false;
}

Result<void> VirtualShadowMeshDraws::AddLight(const VirtualShadowMapList& maps, uint32 light,
                                              uint32 view, Span<const RenderViewResult> cameras,
                                              const VirtualShadowCasters& casters,
                                              const InstanceLodSelection* lods) noexcept {
    if (casters.MeshRows().IsEmpty() && casters.TerrainRows().IsEmpty()) {
        return Result<void>::Success();
    }

    const uint32 number = static_cast<uint32>(lights_.Size());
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

    for (const VirtualShadowMeshRow& row : casters.MeshRows()) {
        if (auto added = AddMeshRow(row, casters, number, view, lods); !added) {
            return added;
        }
    }

    for (const VirtualShadowTerrainRow& row : casters.TerrainRows()) {
        Part part;
        part.row = row.row;
        part.view = view;
        part.terrain = true;
        part.light = number;
        part.flags = row.caster.row & ~polyte_layout::PolyteRowMask;
        part.slots = ElementRange{static_cast<uint32>(slots_.Size()), 1};
        part.instances = 1;
        auto pushed = slots_.TryPushBack(
            PartSlots{row.caster.row & polyte_layout::PolyteRowMask, row.caster.maps, 1});
        if (pushed) {
            pushed = parts_.TryPushBack(part);
        }

        if (!pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualShadowMeshDraws::AddMeshRow(const VirtualShadowMeshRow& row,
                                                const VirtualShadowCasters& casters, uint32 light,
                                                uint32 view,
                                                const InstanceLodSelection* lods) noexcept {
    using platform::PlatformMath;
    const Span<const VirtualShadowMeshChunk> chunks =
        casters.MeshChunks().Slice(row.firstChunk, row.chunkCount);
    const InstanceGroupLods* const group = lods != nullptr ? lods->Find(row.row) : nullptr;
    for (uint64 orders = group != nullptr ? group->lodMask : 1u; orders != 0;
         orders &= orders - 1) {
        const uint32 order = static_cast<uint32>(PlatformMath::CountTrailingZeros64(orders));
        for (uint32 side = 0; side < 2; ++side) {
            Part part;
            part.row = row.row;
            part.view = view;
            part.mirrored = side != 0;
            part.lod = order;
            part.light = light;
            part.flags = row.flags;
            part.slots.first = static_cast<uint32>(slots_.Size());
            for (const VirtualShadowMeshChunk& chunk : chunks) {
                uint64 slots = part.mirrored ? chunk.mirrored : chunk.upright;
                if (slots != 0 && group != nullptr) {
                    slots &= lods->SlotsOf(*group, chunk.chunk, order);
                }

                if (slots == 0) {
                    continue;
                }

                if (auto pushed =
                        slots_.TryPushBack(PartSlots{chunk.firstGpuRow, chunk.maps, slots});
                    !pushed) {
                    return pushed;
                }

                part.instances += static_cast<uint32>(PlatformMath::PopCount64(slots));
            }

            part.slots.count = static_cast<uint32>(slots_.Size()) - part.slots.first;
            if (part.slots.count != 0) {
                if (auto pushed = parts_.TryPushBack(part); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

// 여러 광원에 드는 메시의 (행, LOD)를 하나로 모아 그리기를 묶는다.
Result<void> VirtualShadowMeshDraws::BuildRows(const RenderScene& scene) noexcept {
    using namespace virtual_shadow_mesh_draws;
    for (const Part& part : parts_) {
        if (DependsOnView(scene, part.row, part.terrain)) {
            continue;
        }

        ShadowRowDraws row;
        row.row = part.row;
        row.lod = part.lod;
        (part.mirrored ? row.mirrored : row.upright) = part.instances;
        if (auto pushed = rows_.TryPushBack(row); !pushed) {
            return pushed;
        }
    }

    rows_.Sort([](const ShadowRowDraws& left, const ShadowRowDraws& right) noexcept {
        return left.row != right.row ? left.row < right.row : left.lod < right.lod;
    });
    usize count = 0;
    for (usize index = 0; index < rows_.Size(); ++index) {
        if (count != 0 && rows_[index].row == rows_[count - 1].row &&
            rows_[index].lod == rows_[count - 1].lod) {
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

ElementRange VirtualShadowMeshDraws::DrawsOf(const RenderScene& scene,
                                             const Part& part) const noexcept {
    using namespace virtual_shadow_mesh_draws;
    if (DependsOnView(scene, part.row, part.terrain)) {
        const VirtualShadowViewRow key{part.view, part.terrain, part.row, ElementRange{}};
        return viewRows_[FindViewRow(viewRows_.View(), key)].draws;
    }

    usize at = FindRow(rows_.View(), part.row);
    while (rows_[at].lod != part.lod) {
        ++at;
    }

    return part.mirrored ? rows_[at].mirroredDraws : rows_[at].uprightDraws;
}

// 그릴 것이 있는 Part마다 갈래 하나와 그 인스턴스의 구간을 낸다.
Result<void> VirtualShadowMeshDraws::BuildRuns(const RenderScene& scene) noexcept {
    for (const Part& part : parts_) {
        const ElementRange list = DrawsOf(scene, part);
        if (list.count == 0) {
            continue;
        }

        const uint32 group = static_cast<uint32>(groups_.Size());
        if (auto pushed = groups_.TryPushBack(
                VirtualShadowMeshGroup{part.flags, part.light, list.first, list.count});
            !pushed) {
            return pushed;
        }

        for (const PartSlots& chunk : slots_.View().Slice(part.slots.first, part.slots.count)) {
            if (auto added = runs_.AddSlots(chunk.firstGpuRow, chunk.slots, group, chunk.maps);
                !added) {
                return added;
            }
        }
    }

    return runs_.Finish();
}

Result<void> VirtualShadowMeshDraws::Finish(const RenderScene& scene,
                                            const VirtualShadowViewSources& sources) noexcept {
    if (parts_.IsEmpty()) {
        return Result<void>::Success();
    }

    Result<void> built = BuildRows(scene);
    if (built) {
        built = BuildViewRows(scene, sources);
    }

    if (built) {
        built = BuildRuns(scene);
        if (!built && built.Error() == ErrorCode::CapacityExceeded) {
            runs_.Clear();
            groups_.Clear();
            overflowed_ = true;
            return Result<void>::Success();
        }
    }

    if (!built) {
        Begin(camera_);
    }

    return built;
}

} // namespace rocks::render
