// Polyte 메시의 격자(Docs/Design/Terrain 16.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPolyteGrid.h"

#include <Core/Math/MathUtility.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/RenderData/TerrainMipKind.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>

namespace rocks {

namespace {

// 낮은 LOD의 정점은 quad의 정수배가 아니다. 1/4096로 맞추면 원점이 다른 묶음에서 센 float도
// 정확해서 맞닿은 묶음의 정점이 bit까지 같은 자리에 놓인다.
constexpr double PolyteGridPlaces = 4096.0;
constexpr double PolyteTexelCenter = 0.5;
constexpr int32 PolyteHoleChannel = 0;

double SnapPolyteGrid(double quads) noexcept {
    return math::Floor(quads * PolyteGridPlaces + 0.5) / PolyteGridPlaces;
}

} // namespace

Result<void> TerrainPolyteGrid::MakeLines(int32 subsectionSizeQuads, bool hasSkirtBefore,
                                          bool hasSkirtAfter,
                                          Array<TerrainPolyteLine>& out) const noexcept {
    const int32 subsectionTexels = mipTexels_ / settings_.numSubsections;
    const int32 cells = subsectionTexels - 1;
    const double spacing = static_cast<double>(subsectionSizeQuads) / cells;
    const double fullTexels =
        static_cast<double>(settings_.numSubsections) * (subsectionSizeQuads + 1);
    out.Clear();
    if (auto reserved = out.TryReserve(static_cast<usize>(mipTexels_) + 2); !reserved) {
        return reserved;
    }

    const int32 firstPlace = hasSkirtBefore ? 1 : 0;
    for (int32 texel = 0; texel < mipTexels_; ++texel) {
        const int32 subsection = texel / subsectionTexels;
        const int32 local = texel % subsectionTexels;
        const double localQuads = SnapPolyteGrid(local * spacing);
        TerrainPolyteLine line;
        line.texel = texel;
        line.innerTexel = texel;
        line.place = firstPlace + subsection * cells + local;
        line.quads = static_cast<float>(subsection * subsectionSizeQuads + localQuads);
        line.weightmap = static_cast<float>(
            (subsection * (subsectionSizeQuads + 1) + localQuads + PolyteTexelCenter) / fullTexels);
        line.startsCell = local < cells;
        if (texel == 0 && hasSkirtBefore) {
            TerrainPolyteLine skirt = line;
            skirt.innerTexel = 1;
            skirt.place = 0;
            skirt.quads = static_cast<float>(-SnapPolyteGrid(spacing));
            skirt.isSkirt = true;
            skirt.startsCell = true;
            if (auto added = out.TryPushBack(skirt); !added) {
                return added;
            }
        }

        const bool isBeforeSkirt = texel == mipTexels_ - 1 && hasSkirtAfter;
        line.startsCell = line.startsCell || isBeforeSkirt;
        if (auto added = out.TryPushBack(line); !added) {
            return added;
        }

        if (isBeforeSkirt) {
            TerrainPolyteLine skirt = line;
            skirt.innerTexel = texel - 1;
            ++skirt.place;
            skirt.quads = static_cast<float>(line.quads + SnapPolyteGrid(spacing));
            skirt.isSkirt = true;
            skirt.startsCell = false;
            if (auto added = out.TryPushBack(skirt); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPolyteGrid::Load(const TerrainPolyteSettings& settings,
                                     const TerrainPolyteSource& source,
                                     const TerrainPolyteSkirtSides& sides) noexcept {
    const TerrainMergedData& merged = source.data->merged;
    const int32 subsectionSizeQuads = source.data->componentSizeQuads / settings.numSubsections;
    auto texels = TerrainComponentTexels::Create(subsectionSizeQuads, settings.numSubsections);
    if (!texels) {
        return Result<void>::Failure(texels.Error());
    }

    settings_ = settings;
    mipOffset_ = texels.Value().MipByteOffset(settings.lodIndex);
    mipTexels_ = texels.Value().MipTexels(settings.lodIndex);
    if (auto resized = heights_.TryResize(texels.Value().MipChainByteSize()); !resized) {
        return resized;
    }

    if (auto built = TerrainRenderData::BuildHeightmapMips(texels.Value(), merged.heights.View(),
                                                           merged.normalX.View(),
                                                           merged.normalY.View(), heights_.View());
        !built) {
        return built;
    }

    holes_.Clear();
    if (const Span<const uint8> weights = source.HoleWeights(); !weights.IsEmpty()) {
        if (auto resized = holes_.TryResize(heights_.Size()); !resized) {
            return resized;
        }

        if (auto written = TerrainRenderData::WriteWeightmapChannel(
                texels.Value(), PolyteHoleChannel, weights, holes_.View());
            !written) {
            return written;
        }

        if (auto made = TerrainRenderData::GenerateMips(texels.Value(), TerrainMipKind::Weightmap,
                                                        holes_.View());
            !made) {
            return made;
        }
    }

    if (auto made = MakeLines(subsectionSizeQuads, sides.minX, sides.maxX, linesX_); !made) {
        return made;
    }

    return MakeLines(subsectionSizeQuads, sides.minY, sides.maxY, linesY_);
}

usize TerrainPolyteGrid::TexelByte(int32 x, int32 y) const noexcept {
    const usize texel = static_cast<usize>(y) * static_cast<usize>(mipTexels_) + x;
    return mipOffset_ + texel * TerrainComponentTexels::BytesPerTexel;
}

float TerrainPolyteGrid::TexelHeight(int32 x, int32 y) const noexcept {
    const uint8* texel = heights_.Data() + TexelByte(x, y);
    const uint32 height = (static_cast<uint32>(texel[TerrainRenderData::HeightHighByte]) << 8) |
                          texel[TerrainRenderData::HeightLowByte];
    return TerrainHeightCodec::ToLocalHeight(static_cast<uint16>(height));
}

float TerrainPolyteGrid::Height(int32 x, int32 y) const noexcept {
    const TerrainPolyteLine& lineX = linesX_[x];
    const TerrainPolyteLine& lineY = linesY_[y];
    const float edge = TexelHeight(lineX.texel, lineY.texel);
    if (!lineX.isSkirt && !lineY.isSkirt) {
        return edge;
    }

    // 바깥으로 올라가는 비탈을 이어 가면 skirt가 이웃의 표면 위로 나올 수 있다(UE와 같다).
    const float inner = TexelHeight(lineX.innerTexel, lineY.innerTexel);
    return edge - (math::Max(inner - edge, 0.0f) + settings_.skirtDepth);
}

Vec3 TerrainPolyteGrid::Normal(int32 x, int32 y) const noexcept {
    const uint8* texel = heights_.Data() + TexelByte(linesX_[x].texel, linesY_[y].texel);
    const Vec3d normal = TerrainHeightCodec::UnpackNormal(
        {texel[TerrainRenderData::NormalXByte], texel[TerrainRenderData::NormalYByte]});
    return Vec3(static_cast<float>(normal.x), static_cast<float>(normal.y),
                static_cast<float>(normal.z));
}

uint8 TerrainPolyteGrid::HoleWeight(int32 x, int32 y) const noexcept {
    if (!HasHoles()) {
        return 0;
    }

    return holes_[TexelByte(linesX_[x].texel, linesY_[y].texel) +
                  TerrainRenderData::WeightChannelByte(PolyteHoleChannel)];
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
