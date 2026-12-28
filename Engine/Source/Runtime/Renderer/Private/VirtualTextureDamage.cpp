#include <Renderer/VirtualTextureDamage.h>

#include <Core/Math/MathUtility.h>

// 다시 그릴 범위를 모은다(Docs/Design/VirtualTexture 8.3절, UE FRuntimeVirtualTextureSceneProxy의
// DirtyRects).
namespace rocks::render {

namespace {

// 볼륨이 어느 쪽을 보는지 여기서는 모르므로 넓이 대신 겉넓이로 크기를 잰다.
double HalfSurface(const Box<double>& box) noexcept {
    const Vec3d size = box.Size();
    return size.x * size.y + size.y * size.z + size.z * size.x;
}

using Area = VirtualTextureDamage::Area;

double Growth(const Area& left, const Area& right) noexcept {
    return HalfSurface(left.box.Union(right.box)) - HalfSurface(left.box) - HalfSurface(right.box);
}

Area Union(const Area& left, const Area& right) noexcept {
    return Area{left.box.Union(right.box), math::Max(left.pageMargin, right.pageMargin)};
}

void Insert(Area* areas, uint32& count, const Area& added) noexcept {
    // 이미 덮인 상자는 넣지 않고, 새것이 덮는 상자는 뺀다.
    uint32 kept = 0;
    for (uint32 index = 0; index < count; ++index) {
        if (areas[index].Contains(added)) {
            return;
        }

        if (!added.Contains(areas[index])) {
            areas[kept] = areas[index];
            ++kept;
        }
    }

    count = kept;
    if (count < VirtualTextureDamage::MaxBoxes) {
        areas[count] = added;
        ++count;
        return;
    }

    // 꽉 찼다. 새것까지 넣어 가장 적게 커지는 쌍을 합친다. 같으면 앞의 쌍이다.
    uint32 bestLeft = 0;
    uint32 bestRight = count;
    double best = Growth(areas[0], added);
    for (uint32 left = 0; left < count; ++left) {
        for (uint32 right = left + 1; right <= count; ++right) {
            const double growth = Growth(areas[left], right == count ? added : areas[right]);
            if (growth < best) {
                best = growth;
                bestLeft = left;
                bestRight = right;
            }
        }
    }

    areas[bestLeft] = Union(areas[bestLeft], bestRight == count ? added : areas[bestRight]);
    if (bestRight != count) {
        areas[bestRight] = added;
    }
}

} // namespace

VirtualTextureDamage::VirtualTextureDamage(Allocator& allocator) noexcept : textures_(allocator) {
}

VirtualTextureDamage::Texture*
VirtualTextureDamage::FindOrAdd(RenderVirtualTextureId texture) noexcept {
    for (Texture& target : textures_) {
        if (target.texture == texture) {
            return &target;
        }
    }

    Texture created;
    created.texture = texture;
    if (!textures_.TryPushBack(created)) {
        textures_.Clear();
        everything_ = true;
        return nullptr;
    }

    return &textures_.Last();
}

void VirtualTextureDamage::Add(Span<const RenderVirtualTextureId> textures,
                               const Box<double>& world, bool high, float pageMargin) noexcept {
    if (!world.IsValid()) {
        return;
    }

    for (const RenderVirtualTextureId texture : textures) {
        Texture* const target = everything_ ? nullptr : FindOrAdd(texture);
        if (target == nullptr) {
            return;
        }

        const usize priority = high ? 1 : 0;
        if (!target->all[priority]) {
            Insert(target->areas[priority], target->counts[priority], Area{world, pageMargin});
        }
    }
}

void VirtualTextureDamage::AddAll(RenderVirtualTextureId texture, bool high) noexcept {
    if (Texture* const target = everything_ ? nullptr : FindOrAdd(texture)) {
        target->all[high ? 1 : 0] = true;
        target->counts[high ? 1 : 0] = 0;
    }
}

void VirtualTextureDamage::Clear() noexcept {
    textures_.Clear();
    everything_ = false;
}

} // namespace rocks::render
