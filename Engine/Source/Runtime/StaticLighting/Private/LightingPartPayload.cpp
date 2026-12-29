#include <Core/Move.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>
#include <StaticLighting/LightingPartPayload.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::LightingPartPayload)

namespace rocks {

LightingPartPayload::LightingPartPayload(Allocator& allocator) noexcept : part_(allocator) {
}

LightingPartPayload::~LightingPartPayload() = default;

const LightingPartPayload* LightingPartPayload::From(const LevelLightingPayload* payload) noexcept {
    return payload != nullptr && payload->PayloadType() == TypeKeyOf<LightingPartPayload>()
               ? static_cast<const LightingPartPayload*>(payload)
               : nullptr;
}

const void* LightingPartPayload::PayloadType() const noexcept {
    return TypeKeyOf<LightingPartPayload>();
}

Result<void> LightingPartPayload::Read(Span<const uint8> bytes,
                                       Span<const BulkDataRef> bulk) noexcept {
    if (auto read = ReadLightingPart(bytes, bulk, part_); !read) {
        return read;
    }

    for (LightmapInstanceEntry& entry : part_.instances) {
        NormalizeLightmapScaleAdd(entry);
    }

    return Result<void>::Success();
}

void LightingPartPayload::DropLightmaps() noexcept {
    part_.atlases.Clear();
    part_.instances.Clear();
}

void LightingPartPayload::SetPackage(AssetLease package) noexcept {
    package_ = Move(package);
}

} // namespace rocks
