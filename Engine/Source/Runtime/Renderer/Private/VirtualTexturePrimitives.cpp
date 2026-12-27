#include <Renderer/VirtualTexturePrimitives.h>

#include <Core/Move.h>
#include <Renderer/RenderVirtualTextureVolumeTable.h>

// 런타임 가상 텍스처에 그리는 장면 행의 표다(Docs/Design/VirtualTexture 8.2절).
namespace rocks::render {

namespace {

constexpr int8 MinLodBias = -7;
constexpr int8 MaxLodBias = 8;
constexpr uint8 MaxCullMips = 7;
constexpr uint8 MaxMinCoverage = 7;

bool CanDrawInVirtualTexture(RenderInstanceKind kind) noexcept {
    return kind == RenderInstanceKind::StaticMesh ||
           kind == RenderInstanceKind::InstancedStaticMesh ||
           kind == RenderInstanceKind::SplineMesh;
}

// 볼륨과 설정만 보고 주 pass에서 빼야 하는지 정한다.
bool LeavesMainPass(const VirtualTexturePrimitive& primitive,
                    const RenderVirtualTextureVolumeTable& volumes, bool enabled) noexcept {
    if (primitive.mainPass == RenderVirtualTextureMainPass::Never) {
        return true;
    }

    if (primitive.mainPass == RenderVirtualTextureMainPass::Always || !enabled ||
        !primitive.canDraw) {
        return false;
    }

    for (const RenderVirtualTextureId texture : primitive.Textures()) {
        const RenderVirtualTextureVolumeDesc* const volume = volumes.FindActive(texture);
        if (volume != nullptr && volume->hidePrimitives) {
            return true;
        }
    }

    return false;
}

// 고른 물체는 편집 화면에 남긴다.
bool IsHidden(const VirtualTexturePrimitive& primitive) noexcept {
    return primitive.leavesMainPass && (primitive.flags & RenderInstanceEditorSelected) == 0;
}

} // namespace

VirtualTexturePrimitives::VirtualTexturePrimitives(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator), rows_(allocator) {
}

const char*
VirtualTexturePrimitives::Violation(const RenderPrimitiveVirtualTextureDesc& desc) noexcept {
    if (desc.textures.IsEmpty()) {
        return nullptr;
    }

    if (desc.textures.Size() > RenderMaxVirtualTexturesPerInstance) {
        return "the instance draws into too many virtual textures";
    }

    for (const RenderVirtualTextureId texture : desc.textures) {
        if (texture.IsNull()) {
            return "a virtual texture id is null";
        }
    }

    if (desc.lodBias < MinLodBias || desc.lodBias > MaxLodBias || desc.cullMips > MaxCullMips ||
        desc.minCoverage > MaxMinCoverage ||
        static_cast<uint8>(desc.mainPass) >
            static_cast<uint8>(RenderVirtualTextureMainPass::Always)) {
        return "a virtual texture setting is out of range";
    }

    return nullptr;
}

Result<void> VirtualTexturePrimitives::Reserve(const SceneChangeList& changes,
                                               usize rowCount) noexcept {
    for (const RenderInstanceAdd& add : changes.adds) {
        const uint32 row = add.id.slot.index;
        if (add.desc.virtualTexture.textures.IsEmpty() || add.id.IsNull() || row >= rowCount) {
            continue;
        }

        if (row >= entries_.Size()) {
            if (auto grown = entries_.TryResize(rowCount); !grown) {
                return grown;
            }
        }

        if (entries_[row]) {
            continue;
        }

        auto created = UniquePtr<Entry>::TryMake(*allocator_);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        entries_[row] = Move(created.Value());
    }

    return rows_.TryEnsureCapacity(entries_.Size());
}

VirtualTexturePrimitives::Entry* VirtualTexturePrimitives::FindEntry(uint32 row) noexcept {
    if (row >= entries_.Size() || !entries_[row] || entries_[row]->listIndex == NoIndex) {
        return nullptr;
    }

    return entries_[row].Get();
}

const VirtualTexturePrimitive* VirtualTexturePrimitives::Find(uint32 row) const noexcept {
    if (row >= entries_.Size() || !entries_[row] || entries_[row]->listIndex == NoIndex) {
        return nullptr;
    }

    return &entries_[row]->primitive;
}

uint32 VirtualTexturePrimitives::Add(uint32 row, const RenderInstanceDesc& desc) noexcept {
    const RenderPrimitiveVirtualTextureDesc& source = desc.virtualTexture;
    if (source.textures.IsEmpty()) {
        return desc.flags;
    }

    Entry& entry = *entries_[row];
    entry.primitive = VirtualTexturePrimitive{};
    VirtualTexturePrimitive& primitive = entry.primitive;
    for (const RenderVirtualTextureId texture : source.textures) {
        primitive.textures[primitive.textureCount++] = texture;
    }

    primitive.lodBias = source.lodBias;
    primitive.cullMips = source.cullMips;
    primitive.minCoverage = source.minCoverage;
    primitive.mainPass = source.mainPass;
    primitive.castHiddenShadow = source.castHiddenShadow;
    primitive.canDraw = CanDrawInVirtualTexture(desc.kind);
    primitive.flags = desc.flags;
    entry.listIndex = static_cast<uint32>(rows_.Size());
    // 자리는 Reserve가 잡았다.
    (void)rows_.TryPushBack(row);
    rowsAdded_ = true;
    return desc.flags;
}

void VirtualTexturePrimitives::Remove(uint32 row) noexcept {
    Entry* const entry = FindEntry(row);
    if (entry == nullptr) {
        return;
    }

    const uint32 last = rows_[rows_.Size() - 1];
    rows_[entry->listIndex] = last;
    entries_[last]->listIndex = entry->listIndex;
    entry->listIndex = NoIndex;
    (void)rows_.TryPopBack();
}

uint32 VirtualTexturePrimitives::SetFlags(uint32 row, uint32 flags) noexcept {
    Entry* const entry = FindEntry(row);
    if (entry == nullptr) {
        return flags;
    }

    entry->primitive.flags = flags;
    return EffectiveFlags(row);
}

bool VirtualTexturePrimitives::Update(const RenderVirtualTextureVolumeTable& volumes, bool enabled,
                                      bool shown) noexcept {
    if (!rowsAdded_ && volumes.ChoiceRevision() == choiceRevision_ && enabled == enabled_ &&
        shown == shown_) {
        return false;
    }

    rowsAdded_ = false;
    choiceRevision_ = volumes.ChoiceRevision();
    enabled_ = enabled;
    shown_ = shown;
    for (const uint32 row : rows_) {
        VirtualTexturePrimitive& primitive = entries_[row]->primitive;
        primitive.leavesMainPass = LeavesMainPass(primitive, volumes, enabled);
    }

    return true;
}

uint32 VirtualTexturePrimitives::EffectiveFlags(uint32 row) const noexcept {
    const VirtualTexturePrimitive& primitive = entries_[row]->primitive;
    if (shown_ || !IsHidden(primitive)) {
        return primitive.flags;
    }

    const uint32 hidden =
        RenderInstanceVisible | (primitive.castHiddenShadow ? 0u : RenderInstanceCastShadow);
    return primitive.flags & ~hidden;
}

bool VirtualTexturePrimitives::HidesPerView(uint32 row) const noexcept {
    const VirtualTexturePrimitive* const primitive = Find(row);
    return shown_ && primitive != nullptr && IsHidden(*primitive);
}

void VirtualTexturePrimitives::Clear() noexcept {
    entries_.Clear();
    rows_.Clear();
}

} // namespace rocks::render
