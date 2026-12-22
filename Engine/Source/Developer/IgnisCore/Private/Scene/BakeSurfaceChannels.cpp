#include <Base/Endian.h>
#include <Core/Error.h>
#include <Core/Math/Float16.h>
#include <IgnisCore/Scene/BakeSurfaceChannelInfo.h>
#include <IgnisCore/Scene/BakeSurfaceChannels.h>
#include <IgnisCore/Scene/BakeSurfaceSize.h>
#include <Serialization/Archive.h>
#include <string.h>
#include "BakeSurfaceCheck.h"

// 표면 채널 표기와 형식 검사(Docs/Design/Ignis 14.9.6·14.9.9절). 값은 u16 배열 그대로 쓴다.
namespace rocks {

static_assert(IsLittleEndian, "Surface channel values are written as little-endian memory");

namespace bake_surface_check {

bool ValueCount(uint32 size, uint8 components, BakeSurfaceSampling sampling, uint64& out) noexcept {
    if (sampling == BakeSurfaceSampling::Vertex) {
        out = static_cast<uint64>(size) * components;
        return true;
    }

    if (size == 0 || size > BakeInstanceGridMaxSize) {
        return false;
    }

    out = static_cast<uint64>(size) * size * components;
    return true;
}

bool ImageValid(const BakeSurfaceImage& image, bool present, uint8 components,
                BakeSurfaceSampling sampling) noexcept {
    if (!present) {
        return image.components == 0 && image.size == 0 && image.values.Size() == 0;
    }

    uint64 count = 0;
    if (image.components != components || !ValueCount(image.size, components, sampling, count) ||
        image.values.Size() != count) {
        return false;
    }

    for (const uint16 bits : image.values) {
        if (!Float16::FromBits(bits).IsFinite()) {
            return false;
        }
    }

    return true;
}

} // namespace bake_surface_check

namespace {

namespace bake_surface_channels {

Result<void> WriteImage(ArchiveWriter& writer, const BakeSurfaceImage& image) noexcept {
    if (auto written = writer.WriteU32(image.size); !written) {
        return written;
    }

    if (auto written = writer.WriteU8(image.components); !written) {
        return written;
    }

    const usize count = image.values.Size();
    if (auto written = writer.WriteU64(count); !written) {
        return written;
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    return writer.WriteRaw(Span<const uint8>(reinterpret_cast<const uint8*>(image.values.Data()),
                                             count * sizeof(uint16)));
}

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

Result<void> ReadImage(ArchiveReader& reader, BakeSurfaceSampling sampling, uint8 components,
                       BakeSurfaceImage& out) noexcept {
    const auto size = reader.ReadU32();
    if (!size) {
        return Corrupt();
    }

    const auto storedComponents = reader.ReadU8();
    if (!storedComponents) {
        return Corrupt();
    }

    const auto count = reader.ReadU64();
    if (!count) {
        return Corrupt();
    }

    const bool present = storedComponents.Value() != 0;
    uint64 expected = 0;
    if (present && !bake_surface_check::ValueCount(size.Value(), storedComponents.Value(), sampling,
                                                   expected)) {
        return Corrupt();
    }

    // 남은 byte보다 큰 개수로 메모리를 잡지 않는다.
    if (count.Value() != expected || expected > reader.Remaining() / sizeof(uint16)) {
        return Corrupt();
    }

    const usize valueCount = static_cast<usize>(expected);
    out.size = size.Value();
    out.components = storedComponents.Value();
    out.values.Clear();
    if (valueCount > 0) {
        const auto bytes = reader.ReadRaw(valueCount * sizeof(uint16));
        if (!bytes) {
            return Corrupt();
        }

        auto values = out.values.TryAppendUninitialized(valueCount);
        if (!values) {
            return Result<void>::Failure(values.Error());
        }

        memcpy(values.Value().Data(), bytes.Value().Data(), valueCount * sizeof(uint16));
    }

    return bake_surface_check::ImageValid(out, present, components, sampling)
               ? Result<void>::Success()
               : Corrupt();
}

} // namespace bake_surface_channels

} // namespace

Result<void> WriteBakeSurfaceChannels(ArchiveWriter& writer,
                                      const BakeSurfaceChannels& channels) noexcept {
    for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
        if (auto written = bake_surface_channels::WriteImage(writer, channels.*info.image);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadBakeSurfaceChannels(ArchiveReader& reader, BakeSurfaceSampling sampling,
                                     BakeSurfaceChannels& out) noexcept {
    for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
        if (auto read = bake_surface_channels::ReadImage(reader, sampling, info.components,
                                                         out.*info.image);
            !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
