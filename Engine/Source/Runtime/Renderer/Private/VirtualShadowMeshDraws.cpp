#include <Renderer/VirtualShadowMeshDraws.h>

#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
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

} // namespace virtual_shadow_mesh_draws

VirtualShadowMeshDraws::VirtualShadowMeshDraws(Allocator& allocator) noexcept
    : allocator_(&allocator), draws_(allocator), lists_(allocator), candidates_(allocator),
      lights_(allocator), cameras_(allocator), parts_(allocator), rows_(allocator) {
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
}

Result<void> VirtualShadowMeshDraws::AddLight(const VirtualShadowMapList& maps, uint32 light,
                                              Span<const RenderViewResult> cameras,
                                              const VirtualShadowCasters& casters) noexcept {
    if (casters.MeshRows().IsEmpty()) {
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

    if (auto reserved =
            candidates_.TryEnsureCapacity(candidates_.Size() + casters.MeshCasters().Size());
        !reserved) {
        return reserved;
    }

    for (const VirtualShadowCaster& caster : casters.MeshCasters()) {
        (void)candidates_.TryPushBack(
            VirtualShadowMeshCandidate{caster.row, number, caster.maps, 0, 0});
    }

    for (const VirtualShadowMeshRow& row : casters.MeshRows()) {
        if (auto pushed =
                parts_.TryPushBack(Part{row.row, first + row.first, row.upright, row.mirrored});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualShadowMeshDraws::Finish(const RenderScene& scene) noexcept {
    using namespace virtual_shadow_mesh_draws;
    const auto fail = [this](const Result<void>& status) noexcept {
        Begin(camera_);
        return Result<void>::Failure(status.Error());
    };
    if (parts_.IsEmpty()) {
        return Result<void>::Success();
    }

    // 여러 광원에 드는 행을 하나로 모은다.
    if (auto reserved = rows_.TryReserve(parts_.Size()); !reserved) {
        return fail(reserved);
    }

    for (const Part& part : parts_) {
        ShadowRowDraws row;
        row.row = part.row;
        row.upright = part.upright;
        row.mirrored = part.mirrored;
        (void)rows_.TryPushBack(row);
    }

    rows_.Sort([](const ShadowRowDraws& left, const ShadowRowDraws& right) noexcept {
        return left.row < right.row;
    });
    usize count = 1;
    for (usize index = 1; index < rows_.Size(); ++index) {
        ShadowRowDraws& last = rows_[count - 1];
        if (rows_[index].row == last.row) {
            last.upright += rows_[index].upright;
            last.mirrored += rows_[index].mirrored;
        } else {
            rows_[count++] = rows_[index];
        }
    }

    (void)rows_.TryResize(count);
    if (auto built = BuildShadowRowDraws(scene, Span<ShadowRowDraws>(rows_.Data(), rows_.Size()),
                                         *allocator_, draws_, lists_);
        !built) {
        return fail(built);
    }

    // 목록이 빈 인스턴스를 빼며 앞으로 당긴다. parts_의 구간은 이어져 있고 차례대로다.
    usize kept = 0;
    for (const Part& part : parts_) {
        const ShadowRowDraws& row = rows_[FindRow(rows_.View(), part.row)];
        for (uint32 index = 0; index < part.upright + part.mirrored; ++index) {
            const ElementRange& list = index < part.upright ? row.uprightDraws : row.mirroredDraws;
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
