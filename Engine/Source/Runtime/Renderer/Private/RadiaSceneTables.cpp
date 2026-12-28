#include <Renderer/RadiaSceneTables.h>

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RenderView.h>
#include <Shared/RadiaSceneLayout.h>

namespace rocks::render {

namespace {

using shader::ShaderFloat3;
using shader::ShaderUint2;
using shader::ShaderUint4;

static_assert(RadiaScenePageSize == RadiaPhysicalPageSize &&
                  RadiaSceneSharedPageLevel == RadiaSharedPageLevel &&
                  RadiaSceneTileSize == RadiaMinAllocationSize &&
                  RadiaNoMeshCards == NoRadiaMeshCards && RadiaMaxCardLevel <= RadiaPageLevelMask,
              "the shader layout must match the CPU surface cache constants");
static_assert(RenderMeshMaxCards <= 32, "a direction mask holds one bit for each card");

// 인스턴스는 아직 광원 채널을 고르지 않는다. 기본 채널에 있다.
constexpr uint32 RadiaDefaultLightingChannels = 1;
// 자리가 없는 카드의 texel 크기(cm)다.
constexpr float RadiaUnmappedTexelSize = 100.0f;

uint32 PackHalves(uint32 low, uint32 high) noexcept {
    return low | (high << 16u);
}

// x·y·z의 float bit 셋과 w다.
template <typename Vector>
ShaderUint4 PackVector(const Vector& value, uint32 w) noexcept {
    return ShaderUint4{platform::BitCast<uint32>(static_cast<float>(value.x)),
                       platform::BitCast<uint32>(static_cast<float>(value.y)),
                       platform::BitCast<uint32>(static_cast<float>(value.z)), w};
}

ShaderUint4 PackRect(float minX, float minY, float maxX, float maxY) noexcept {
    return ShaderUint4{platform::BitCast<uint32>(minX), platform::BitCast<uint32>(minY),
                       platform::BitCast<uint32>(maxX), platform::BitCast<uint32>(maxY)};
}

uint32 PackPageCounts(const RadiaResidentLevel& level) noexcept {
    return PackHalves(level.layout.pagesX, level.layout.pagesY);
}

// 단계의 축마다 해상도(texel)다.
uint32 LevelWidth(const RadiaCardLevel& level) noexcept {
    return level.pagesX * level.pageWidth;
}

uint32 LevelHeight(const RadiaCardLevel& level) noexcept {
    return level.pagesY * level.pageHeight;
}

void EncodeCard(const RadiaScene& radia, uint32 index, ShaderUint4* out) noexcept {
    for (uint32 row = 0; row < RadiaCardUint4Count; ++row) {
        out[row] = ShaderUint4{};
    }

    const RadiaCard& card = radia.Card(index);
    if (card.meshCards == NoRadiaMeshCards) {
        return;
    }

    const RadiaSurfaceCache& cache = radia.SurfaceCache();
    const uint32 baseLevel = cache.BaseLevel(index);
    const RadiaCardLevelBias bias = RadiaCardLevelBiasOf(card.halfExtent.x, card.halfExtent.y);
    ShaderFloat3 high;
    ShaderFloat3 low;
    SplitDoubleFloat(card.origin, high, low);
    const bool terrain = radia.MeshCards(card.meshCards).terrain;
    const uint32 flags =
        bias.x | (bias.y << RadiaCardBiasYShift) | (card.direction << RadiaCardDirectionShift) |
        (RadiaDefaultLightingChannels << RadiaCardLightingChannelsShift) |
        (baseLevel != 0 ? RadiaCardVisible : 0u) | (terrain ? RadiaCardHeightfield : 0u);
    out[RadiaCardOriginHigh] = PackVector(high, flags);
    out[RadiaCardAxes] = PackVector(Vec3(card.axisX.x, card.axisY.x, card.axisZ.x),
                                    platform::BitCast<uint32>(low.x));
    out[RadiaCardAxes + 1] = PackVector(Vec3(card.axisX.y, card.axisY.y, card.axisZ.y),
                                        platform::BitCast<uint32>(low.y));
    out[RadiaCardAxes + 2] = PackVector(Vec3(card.axisX.z, card.axisY.z, card.axisZ.z),
                                        platform::BitCast<uint32>(low.z));
    float texelSize = RadiaUnmappedTexelSize;
    if (baseLevel != 0) {
        const RadiaResidentLevel& base = cache.Level(index, baseLevel);
        const RadiaResidentLevel& finest = cache.Level(index, cache.FinestLevel(index));
        out[RadiaCardPages] = ShaderUint4{PackPageCounts(base), base.firstPage,
                                          PackPageCounts(finest), finest.firstPage};
        texelSize = 0.5f * (card.halfExtent.x / static_cast<float>(LevelWidth(base.layout)) +
                            card.halfExtent.y / static_cast<float>(LevelHeight(base.layout)));
    }

    out[RadiaCardLocalCenter] = PackVector(card.center, card.localAxisX | (card.localAxisY << 3u) |
                                                            (card.localAxisZ << 6u));
    out[RadiaCardExtent] = PackVector(card.halfExtent, platform::BitCast<uint32>(texelSize));
}

void EncodeMeshCards(const RadiaScene& radia, uint32 index, ShaderUint4* out) noexcept {
    for (uint32 row = 0; row < RadiaMeshCardsUint4Count; ++row) {
        out[row] = ShaderUint4{};
    }

    if (!radia.HasMeshCards(index)) {
        return;
    }

    const RadiaMeshCards& placed = radia.MeshCards(index);
    ShaderFloat3 high;
    ShaderFloat3 low;
    SplitDoubleFloat(placed.origin, high, low);
    out[RadiaMeshCardsOriginHigh] = PackVector(high, 0);
    out[RadiaMeshCardsAxes] = PackVector(placed.axes[0], platform::BitCast<uint32>(low.x));
    out[RadiaMeshCardsAxes + 1] = PackVector(placed.axes[1], platform::BitCast<uint32>(low.y));
    out[RadiaMeshCardsAxes + 2] = PackVector(placed.axes[2], platform::BitCast<uint32>(low.z));
    out[RadiaMeshCardsRange] =
        ShaderUint4{placed.firstCard,
                    placed.cardCount | (placed.mostlyTwoSided ? RadiaMeshCardsMostlyTwoSided : 0u) |
                        (placed.terrain ? RadiaMeshCardsHeightfield : 0u),
                    placed.directionMasks[0], placed.directionMasks[1]};
    out[RadiaMeshCardsMasks] = ShaderUint4{placed.directionMasks[2], placed.directionMasks[3],
                                           placed.directionMasks[4], placed.directionMasks[5]};
}

void EncodePage(const RadiaSurfaceCache& cache, uint32 index, ShaderUint2& page,
                ShaderUint4* cardPage) noexcept {
    page = ShaderUint2{};
    for (uint32 row = 0; row < RadiaCardPageUint4Count; ++row) {
        cardPage[row] = ShaderUint4{};
    }

    const RadiaSurfacePage& source = cache.Page(index);
    if (source.card == LinkedIndexList::NoIndex) {
        return;
    }

    page.x = source.sampleX | (source.sampleY << RadiaPageSampleYShift) |
             (source.sampleLevelX << RadiaPageLevelXShift) |
             (source.sampleLevelY << RadiaPageLevelYShift);
    page.y = source.samplePage;
    const RadiaResidentLevel& level = cache.Level(source.card, source.level);
    cardPage[RadiaCardPageOwner] =
        ShaderUint4{source.card, level.firstPage,
                    source.mapped ? PackHalves(source.atlas.width, source.atlas.height) : 0u,
                    PackHalves(LevelWidth(level.layout) / RadiaSceneTileSize,
                               LevelHeight(level.layout) / RadiaSceneTileSize)};
    cardPage[RadiaCardPageCardRect] = PackRect(source.cardRect.minX, source.cardRect.minY,
                                               source.cardRect.maxX, source.cardRect.maxY);
    if (source.mapped) {
        const float scale = 1.0f / static_cast<float>(cache.AtlasPages() * RadiaPhysicalPageSize);
        const auto uv = [scale](uint32 texel) noexcept {
            return static_cast<float>(texel) * scale;
        };
        cardPage[RadiaCardPageAtlasRect] = PackRect(uv(source.atlas.x), uv(source.atlas.y),
                                                    uv(source.atlas.x + source.atlas.width),
                                                    uv(source.atlas.y + source.atlas.height));
    }
}

// 전체이거나 바뀐 구간인 번호마다 encode를 부른다.
template <typename Encode>
void ForEachChanged(bool all, uint32 count, Span<const ElementRange> dirty,
                    const Encode& encode) noexcept {
    const ElementRange whole{0, count};
    for (const ElementRange& range : all ? Span<const ElementRange>(&whole, 1) : dirty) {
        for (uint32 index = range.first; index < math::Min(range.first + range.count, count);
             ++index) {
            encode(index);
        }
    }
}

} // namespace

RadiaSceneTables::RadiaSceneTables(Allocator& allocator) noexcept
    : cards_(allocator), meshCards_(allocator), pages_(allocator), cardPages_(allocator),
      instances_(allocator), gpuRows_(allocator), heightfields_(allocator),
      dirtyInstances_(allocator) {
}

Result<void> RadiaSceneTables::Update(const RadiaScene& radia, const GpuScene& gpuScene) noexcept {
    if (!synced_ || radia.ResetCount() != resetCount_) {
        cards_.Clear();
        meshCards_.Clear();
        pages_.Clear();
        cardPages_.Clear();
        instances_.Clear();
        gpuRows_.Clear();
        heightfields_.Clear();
        dirtyInstances_.Clear();
        all_ = true;
    }

    // 실패하면 다음 갱신이 처음부터 다시 적는다.
    synced_ = false;
    if (auto refreshed = Refresh(radia, gpuScene); !refreshed) {
        return refreshed;
    }

    resetCount_ = radia.ResetCount();
    synced_ = true;
    return Result<void>::Success();
}

Result<void> RadiaSceneTables::Refresh(const RadiaScene& radia, const GpuScene& gpuScene) noexcept {
    const RadiaSurfaceCache& cache = radia.SurfaceCache();
    const uint32 cardCount = radia.CardSlotCount();
    const uint32 meshCardsCount = radia.MeshCardsSlotCount();
    const uint32 pageCount = cache.PageCount();
    if (auto sized = cards_.TryResize(usize{cardCount} * RadiaCardUint4Count); !sized) {
        return sized;
    }

    if (auto sized = meshCards_.TryResize(usize{meshCardsCount} * RadiaMeshCardsUint4Count);
        !sized) {
        return sized;
    }

    if (auto sized = pages_.TryResize(pageCount); !sized) {
        return sized;
    }

    if (auto sized = cardPages_.TryResize(usize{pageCount} * RadiaCardPageUint4Count); !sized) {
        return sized;
    }

    ForEachChanged(all_, cardCount, cache.DirtyCards().Ranges(), [&](uint32 index) noexcept {
        EncodeCard(radia, index, &cards_[usize{index} * RadiaCardUint4Count]);
    });
    ForEachChanged(all_, meshCardsCount, radia.DirtyMeshCards(), [&](uint32 index) noexcept {
        EncodeMeshCards(radia, index, &meshCards_[usize{index} * RadiaMeshCardsUint4Count]);
    });
    ForEachChanged(all_, pageCount, cache.DirtyPages().Ranges(), [&](uint32 index) noexcept {
        EncodePage(cache, index, pages_[index],
                   &cardPages_[usize{index} * RadiaCardPageUint4Count]);
    });
    if (auto listed = UpdateHeightfields(radia); !listed) {
        return listed;
    }

    return UpdateInstances(radia, gpuScene);
}

Result<void> RadiaSceneTables::UpdateHeightfields(const RadiaScene& radia) noexcept {
    heightfields_.Clear();
    for (uint32 index = 0; index < radia.MeshCardsSlotCount(); ++index) {
        if (!radia.HasMeshCards(index) || !radia.MeshCards(index).terrain) {
            continue;
        }

        const RadiaMeshCards& placed = radia.MeshCards(index);
        uint32 entry[RadiaHeightfieldUints] = {};
        entry[RadiaHeightfieldCard] = RadiaHeightfieldEntry | placed.firstCard |
                                      (placed.terrainCastsShadow ? RadiaHeightfieldCastShadow : 0u);
        entry[RadiaHeightfieldRow] = placed.terrainGpuRow;
        if (auto pushed = heightfields_.TryAppend(Span<const uint32>(entry)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> RadiaSceneTables::UpdateInstances(const RadiaScene& radia,
                                               const GpuScene& gpuScene) noexcept {
    // 셰이더가 읽는 행은 모두 표 안에 있다.
    if (auto grown = instances_.TryEnsureCapacity(gpuScene.InstanceCount()); !grown) {
        return grown;
    }

    while (instances_.Size() < gpuScene.InstanceCount()) {
        (void)instances_.TryPushBack(RadiaNoMeshCards);
    }

    if (auto grown = gpuRows_.TryEnsureCapacity(radia.MeshCardsSlotCount()); !grown) {
        return grown;
    }

    while (gpuRows_.Size() < radia.MeshCardsSlotCount()) {
        (void)gpuRows_.TryPushBack(NoGpuSceneRow);
    }

    // 장면 행은 늦게 GPU 행을 받기도 하고 받은 행이 바뀌기도 한다. 놓은 묶음을 모두 견준다. 다른
    // 묶음이 물려받을 수 있으므로 옛 칸을 먼저 비운다.
    const auto wantedRow = [&](uint32 index) noexcept {
        if (!radia.HasMeshCards(index)) {
            return NoGpuSceneRow;
        }

        const RadiaMeshCards& placed = radia.MeshCards(index);
        return placed.terrain ? placed.terrainGpuRow
                              : SceneInstanceGpuRow(gpuScene, placed.instance);
    };
    for (uint32 index = 0; index < gpuRows_.Size(); ++index) {
        const uint32 written = gpuRows_[index];
        if (written != NoGpuSceneRow && written != wantedRow(index)) {
            instances_[written] = RadiaNoMeshCards;
            gpuRows_[index] = NoGpuSceneRow;
            if (auto marked = dirtyInstances_.Mark(written); !marked) {
                return marked;
            }
        }
    }

    for (uint32 index = 0; index < gpuRows_.Size(); ++index) {
        const uint32 row = wantedRow(index);
        if (gpuRows_[index] == row || row >= instances_.Size()) {
            continue;
        }

        instances_[row] = index;
        gpuRows_[index] = row;
        if (auto marked = dirtyInstances_.Mark(row); !marked) {
            return marked;
        }
    }

    return dirtyInstances_.BuildRanges(static_cast<uint32>(instances_.Size()));
}

} // namespace rocks::render
