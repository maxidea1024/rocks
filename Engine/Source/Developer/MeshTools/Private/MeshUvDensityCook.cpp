#include "MeshUvDensityCook.h"

#include <Base/Endian.h>
#include <Core/Algorithms.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Platform/Memory.h>

namespace rocks::mesh_cook {

namespace {

// UE UE_SMALL_NUMBER다. 넓이의 두 배가 이보다 작은 삼각형은 세지 않는다.
constexpr double SmallArea = 1.e-8;
// 밀도의 양 끝에서 버리는 비율이다(UE FUVDensityAccumulator).
constexpr double DiscardedFraction = 0.1;

// 삼각형 하나의 밀도와 가중치다. 가중치는 √(넓이 × 2)이다. 배율은 나눌 때 없어진다.
struct TriangleDensity {
    double density = 0.0;
    double weight = 0.0;
};

struct DensitySum {
    double weighted = 0.0;
    double weight = 0.0;
};

// 쿠킹한 LOD byte에서 값을 푼다.
class LodReader {
public:
    explicit LodReader(const UvDensityLod& lod) noexcept
        : lod_(lod), wideIndices_(lod.indexFormat ==
                                  graphics::IndexFormatNumber(graphics::IndexFormat::UInt32)) {
        for (const MeshRenderStream& stream : lod.texCoords) {
            const auto format = FormatOf(stream);
            channels_ +=
                format == graphics::VertexFormat::Half4 || format == graphics::VertexFormat::Float4
                    ? 2u
                    : 1u;
        }
    }

    uint32 Channels() const noexcept {
        return math::Min(channels_, MeshUvDensityChannels);
    }

    uint32 Index(usize at) const noexcept {
        const uint8* const data = lod_.bytes.Data() + lod_.indices.offset;
        return wideIndices_ ? LoadLittleEndian<uint32>(data + at * sizeof(uint32))
                            : LoadLittleEndian<uint16>(data + at * sizeof(uint16));
    }

    Vec3d Position(uint32 vertex) const noexcept {
        const uint8* const at =
            lod_.bytes.Data() + lod_.positions.offset + usize{vertex} * PositionBytes;
        return Vec3d(Float(at), Float(at + sizeof(float)), Float(at + 2 * sizeof(float)));
    }

    Vec2d TexCoord(uint32 channel, uint32 vertex) const noexcept {
        const MeshRenderStream& stream = lod_.texCoords[channel / 2];
        const graphics::VertexFormat format = FormatOf(stream);
        const bool half =
            format == graphics::VertexFormat::Half2 || format == graphics::VertexFormat::Half4;
        const usize width = half ? sizeof(uint16) : sizeof(float);
        const uint8* const at = lod_.bytes.Data() + stream.offset +
                                usize{vertex} * graphics::VertexFormatSize(format) +
                                (channel % 2) * 2 * width;
        return half ? Vec2d(Half(at), Half(at + width)) : Vec2d(Float(at), Float(at + width));
    }

private:
    static constexpr usize PositionBytes = 3 * sizeof(float);

    static graphics::VertexFormat FormatOf(const MeshRenderStream& stream) noexcept {
        auto format = graphics::VertexFormatFromNumber(stream.vertexFormat);
        return format ? format.Value() : graphics::VertexFormat::Float2;
    }

    static double Float(const uint8* at) noexcept {
        return static_cast<double>(platform::BitCast<float>(LoadLittleEndian<uint32>(at)));
    }

    static double Half(const uint8* at) noexcept {
        return static_cast<double>(Float16::FromBits(LoadLittleEndian<uint16>(at)).ToFloat());
    }

    const UvDensityLod& lod_;
    bool wideIndices_ = false;
    uint32 channels_ = 0;
};

// UV 삼각형 넓이의 두 배다(UE GetUVChannelArea).
double DoubledUvArea(const Vec2d& a, const Vec2d& b, const Vec2d& c) noexcept {
    return math::Abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
}

// 섹션 하나의 삼각형을 채널마다 모아 sums에 더한다. triangles는 채널마다의 임시 자리다.
Result<void> AddSection(const LodReader& reader, const MeshRenderSection& section,
                        Array<TriangleDensity>& triangles,
                        DensitySum (&sums)[MeshUvDensityChannels]) noexcept {
    for (uint32 channel = 0; channel < reader.Channels(); ++channel) {
        triangles.Clear();
        if (auto reserved = triangles.TryReserve(section.triangleCount); !reserved) {
            return reserved;
        }

        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            const usize first = usize{section.firstIndex} + usize{triangle} * 3;
            const uint32 corners[3] = {reader.Index(first), reader.Index(first + 1),
                                       reader.Index(first + 2)};
            const Vec3d origin = reader.Position(corners[0]);
            // 넓이는 둘 다 두 배다(UE GetTriangleArea).
            const double area =
                Cross(reader.Position(corners[1]) - origin, reader.Position(corners[2]) - origin)
                    .Length();
            const double uvArea = DoubledUvArea(reader.TexCoord(channel, corners[0]),
                                                reader.TexCoord(channel, corners[1]),
                                                reader.TexCoord(channel, corners[2]));
            // NaN도 여기서 빠진다.
            if (area > SmallArea && uvArea > SmallArea) {
                (void)triangles.TryPushBack(
                    TriangleDensity{math::Sqrt(area / uvArea), math::Sqrt(area)});
            }
        }

        algo::Sort(triangles.View(),
                   [](const TriangleDensity& a, const TriangleDensity& b) noexcept {
                       return a.density != b.density ? a.density < b.density : a.weight < b.weight;
                   });
        const usize discarded =
            static_cast<usize>(DiscardedFraction * static_cast<double>(triangles.Size()));
        for (usize at = discarded; at < triangles.Size() - discarded; ++at) {
            sums[channel].weighted += triangles[at].density * triangles[at].weight;
            sums[channel].weight += triangles[at].weight;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> MeasureSlotUvDensities(Span<const UvDensityLod> lods,
                                    const StructRefArray<MeshMaterialSlot>& slots,
                                    Array<MeshUvDensity>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(slots.Size()); !reserved) {
        return reserved;
    }

    Array<TriangleDensity> triangles(out.GetAllocator());
    for (usize slot = 0; slot < slots.Size(); ++slot) {
        MeshUvDensity density = slots[slot].uvDensity;
        if (!density.overrideDensities) {
            DensitySum sums[MeshUvDensityChannels] = {};
            for (const UvDensityLod& lod : lods) {
                const LodReader reader(lod);
                for (const MeshRenderSection& section : lod.sections) {
                    if (section.materialIndex != slot) {
                        continue;
                    }

                    if (auto added = AddSection(reader, section, triangles, sums); !added) {
                        out.Clear();
                        return added;
                    }
                }
            }

            for (uint32 channel = 0; channel < MeshUvDensityChannels; ++channel) {
                const float value =
                    sums[channel].weight > SmallArea
                        ? static_cast<float>(sums[channel].weighted / sums[channel].weight)
                        : 0.0f;
                density.localUvDensities[channel] = math::IsFinite(value) ? value : 0.0f;
            }
        }

        density.initialized = true;
        (void)out.TryPushBack(density);
    }

    return Result<void>::Success();
}

void SwapSlotUvDensities(StructRefArray<MeshMaterialSlot>& slots,
                         Span<MeshUvDensity> densities) noexcept {
    for (usize slot = 0; slot < densities.Size(); ++slot) {
        const MeshUvDensity held = slots[slot].uvDensity;
        slots[slot].uvDensity = densities[slot];
        densities[slot] = held;
    }
}

} // namespace rocks::mesh_cook
