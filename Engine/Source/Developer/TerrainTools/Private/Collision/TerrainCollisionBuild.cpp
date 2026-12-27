// 지형 충돌 데이터 만들기(Docs/Design/Terrain 4.6절 4 — UE LandscapeEdit.cpp FCollisionSize
// :1476–1482, UpdateCollisionHeightBuffer :1757–1829, UpdateDominantLayerBuffer :1831–1908,
// UpdateCollisionLayerData :1910–, LandscapeCollision.cpp GenerateCollisionData ResolveMaterials
// :1259–1301).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include <Base/NumericLimits.h>
#include <Collision/BodyMaterial.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/Layers/TerrainHoleWeight.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/Collision/TerrainCollisionBuild.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/RenderData/TerrainWeightmapComponentLayers.h>
#include <TerrainTools/RenderData/TerrainWeightmapTexture.h>
#include <World/Physics/HeightfieldData.h>
#include <World/WorldLog.h>

namespace rocks {

namespace {

// weight 최소값을 uint8로 바꾸는 배수다(UE GetMinimumCollisionRelevanceWeight() * 255).
constexpr float CollisionBuildWeightScale = 255.0f;

// 구멍 layer가 이긴 정점의 우세 weight다(UE INT_MAX — 뒤 layer가 이기지 못한다).
constexpr int32 CollisionBuildHoleWeight = NumericLimits<int32>::Max();

// 높이 상위 byte를 옮기는 bit 수다(UE TexData.R << 8 | TexData.G).
constexpr uint32 CollisionBuildHeightHighShift = 8;

// 형상 수다: 복잡 형상만 있을 때와 단순 형상까지 있을 때.
constexpr usize CollisionBuildComplexShapes = 1;
constexpr usize CollisionBuildMaxShapes = 2;

// 우세 layer 후보 하나다(UE CandidateLayers와 그 layer info 값).
struct CollisionBuildCandidate {
    AssetId layerInfo{};
    Span<const uint8> weights;
    bool hole = false;
    uint8 minimumWeight = 0;
    AssetId physicalMaterial{};
};

// 형상 하나(복잡 또는 단순)의 크기와 mip이다.
struct CollisionBuildShape {
    int32 mip = 0;
    int32 sizeQuads = 0;
};

// 형상 정점마다 그 값을 주는 mip texel 번호(mip 안 행 우선)를 채운다. subsection을 행 우선으로 훑고
// 공유 경계는 뒤 subsection이 덮는다(UE UpdateCollisionHeightBuffer·UpdateDominantLayerBuffer의
// 반복 순서). 정점은 모두 한 번 이상 쓰인다.
Result<void> CollisionBuildVertexTexels(const TerrainComponentTexels& texels,
                                        const CollisionBuildShape& shape,
                                        Array<uint32>& vertexTexels) noexcept {
    const int32 subsectionVerts = texels.SubsectionTexels() >> shape.mip;
    const int32 subsectionQuads = subsectionVerts - 1;
    const usize sizeVerts = static_cast<usize>(shape.sizeQuads) + 1;
    const usize mipSide = static_cast<usize>(texels.MipTexels(shape.mip));
    vertexTexels.Clear();
    if (auto resized = vertexTexels.TryResize(sizeVerts * sizeVerts); !resized) {
        return resized;
    }

    const int32 subsections = texels.NumSubsections();
    for (int32 subsectionY = 0; subsectionY < subsections; ++subsectionY) {
        for (int32 subsectionX = 0; subsectionX < subsections; ++subsectionX) {
            for (int32 vertY = 0; vertY <= subsectionQuads; ++vertY) {
                for (int32 vertX = 0; vertX <= subsectionQuads; ++vertX) {
                    const usize texX = static_cast<usize>(subsectionVerts * subsectionX + vertX);
                    const usize texY = static_cast<usize>(subsectionVerts * subsectionY + vertY);
                    const usize compX = static_cast<usize>(subsectionQuads * subsectionX + vertX);
                    const usize compY = static_cast<usize>(subsectionQuads * subsectionY + vertY);
                    vertexTexels[compY * sizeVerts + compX] =
                        static_cast<uint32>(texY * mipSide + texX);
                }
            }
        }
    }

    return Result<void>::Success();
}

// heightmap 사슬의 형상 mip에서 정점 높이를 읽는다.
Result<void> CollisionBuildHeights(const TerrainComponentTexels& texels,
                                   Span<const uint8> heightmapMipChain, int32 mip,
                                   Span<const uint32> vertexTexels,
                                   Array<uint16>& heights) noexcept {
    heights.Clear();
    if (auto resized = heights.TryResize(vertexTexels.Size()); !resized) {
        return resized;
    }

    const uint8* mipBytes = heightmapMipChain.Data() + texels.MipByteOffset(mip);
    for (usize vertex = 0; vertex < vertexTexels.Size(); ++vertex) {
        const uint8* texel = mipBytes + static_cast<usize>(vertexTexels[vertex]) *
                                            TerrainComponentTexels::BytesPerTexel;
        heights[vertex] =
            static_cast<uint16>((static_cast<uint32>(texel[TerrainRenderData::HeightHighByte])
                                 << CollisionBuildHeightHighShift) |
                                static_cast<uint32>(texel[TerrainRenderData::HeightLowByte]));
    }

    return Result<void>::Success();
}

// 후보 weight를 형상 정점마다 읽어 둔 값이다(후보 c의 정점 v는 [c × vertexCount + v]).
struct CollisionBuildShapeWeights {
    explicit CollisionBuildShapeWeights(Allocator& allocator) noexcept
        : vertexTexels(allocator), weights(allocator) {
    }

    CollisionBuildShape shape;
    Array<uint32> vertexTexels;
    Array<uint8> weights;
};

// 후보 넷씩 한 weightmap 사슬의 channel에 넣어 mip을 만들고(channel마다 따로 평균한다 — 규칙 5),
// 형상마다 그 mip의 weight를 읽는다.
Result<void> CollisionBuildReadWeights(const TerrainComponentTexels& texels,
                                       Span<const CollisionBuildCandidate> candidates,
                                       Span<CollisionBuildShapeWeights* const> shapes) noexcept {
    for (CollisionBuildShapeWeights* shape : shapes) {
        shape->weights.Clear();
        if (auto resized = shape->weights.TryResize(candidates.Size() * shape->vertexTexels.Size());
            !resized) {
            return resized;
        }
    }

    Array<uint8> chain(TerrainAllocator());
    if (auto resized = chain.TryResize(texels.MipChainByteSize()); !resized) {
        return resized;
    }

    constexpr usize PackChannels = static_cast<usize>(TerrainWeightmapTexture::ChannelCount);
    for (usize first = 0; first < candidates.Size(); first += PackChannels) {
        const usize count = math::Min(PackChannels, candidates.Size() - first);
        Span<const uint8> planes[PackChannels] = {};
        TerrainWeightmapTexture texture;
        texture.channelsInUse = static_cast<int32>(count);
        for (usize channel = 0; channel < count; ++channel) {
            planes[channel] = candidates[first + channel].weights;
            texture.channels[channel].componentIndex = 0;
            texture.channels[channel].layerIndex = static_cast<int32>(channel);
        }

        TerrainWeightmapComponentLayers component;
        component.layers = Span<const Span<const uint8>>(planes, count);
        auto built = TerrainRenderData::BuildWeightmapMips(
            texels, texture, Span<const TerrainWeightmapComponentLayers>(&component, 1),
            chain.View());
        if (!built) {
            return built;
        }

        for (CollisionBuildShapeWeights* shape : shapes) {
            const usize vertexCount = shape->vertexTexels.Size();
            const uint8* mipBytes = chain.Data() + texels.MipByteOffset(shape->shape.mip);
            for (usize channel = 0; channel < count; ++channel) {
                const usize byte =
                    TerrainRenderData::WeightChannelByte(static_cast<int32>(channel));
                uint8* out = shape->weights.Data() + (first + channel) * vertexCount;
                for (usize vertex = 0; vertex < vertexCount; ++vertex) {
                    out[vertex] = mipBytes[static_cast<usize>(shape->vertexTexels[vertex]) *
                                               TerrainComponentTexels::BytesPerTexel +
                                           byte];
                }
            }
        }
    }

    return Result<void>::Success();
}

// 정점마다 우세 layer를 정한다(UE UpdateDominantLayerBuffer :1876–1895).
Result<void> CollisionBuildDominant(Span<const CollisionBuildCandidate> candidates,
                                    const CollisionBuildShapeWeights& shape,
                                    Array<uint8>& dominant) noexcept {
    const usize vertexCount = shape.vertexTexels.Size();
    dominant.Clear();
    if (auto resized = dominant.TryResize(vertexCount); !resized) {
        return resized;
    }

    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        uint8 dominantLayer = TerrainCollisionNoDominantLayer;
        int32 dominantWeight = 0;
        for (usize layer = 0; layer < candidates.Size(); ++layer) {
            const uint8 weight = shape.weights[layer * vertexCount + vertex];
            const CollisionBuildCandidate& candidate = candidates[layer];
            if (candidate.hole) {
                if (weight > TerrainHoleWeightThreshold) {
                    dominantLayer = static_cast<uint8>(layer);
                    dominantWeight = CollisionBuildHoleWeight;
                }
            } else if (static_cast<int32>(weight) > dominantWeight &&
                       weight >= candidate.minimumWeight) {
                dominantLayer = static_cast<uint8>(layer);
                dominantWeight = weight;
            }
        }

        dominant[vertex] = dominantLayer;
    }

    return Result<void>::Success();
}

// 충돌 정점 하나의 한 축이 component 격자에 놓인 자리다. 정수 비(index × componentQuads ÷ quads)라
// 끝 정점이 정확히 끝에 놓인다.
struct CollisionBuildMapAxis {
    usize base = 0;
    // base에서 다음 정점까지 가운데 quads로 나눈 몫이다(quads 미만).
    int64 rest = 0;
};

CollisionBuildMapAxis CollisionBuildMapAxisOf(usize index, int32 componentQuads,
                                              int32 quads) noexcept {
    const usize scaled = index * static_cast<usize>(componentQuads);
    return {scaled / static_cast<usize>(quads),
            static_cast<int64>(scaled % static_cast<usize>(quads))};
}

// 머티리얼이 옮긴 만큼 형상 높이를 옮긴다. offsets는 component 정점마다의 차이다.
void CollisionBuildMoveHeights(Span<const int16> offsets, int32 componentQuads, int32 sizeQuads,
                               Array<uint16>& heights) noexcept {
    const usize sizeVerts = static_cast<usize>(sizeQuads) + 1;
    const usize mapVerts = static_cast<usize>(componentQuads) + 1;
    const int64 unit = sizeQuads;
    const int64 area = unit * unit;
    for (usize y = 0; y < sizeVerts; ++y) {
        const CollisionBuildMapAxis row = CollisionBuildMapAxisOf(y, componentQuads, sizeQuads);
        for (usize x = 0; x < sizeVerts; ++x) {
            const CollisionBuildMapAxis column =
                CollisionBuildMapAxisOf(x, componentQuads, sizeQuads);
            // 몫이 0인 쪽의 다음 정점은 읽지 않는다: 끝 정점의 다음은 격자 밖이다.
            const auto offsetAt = [&](usize stepX, usize stepY) noexcept {
                return static_cast<int64>(
                    offsets[(row.base + stepY) * mapVerts + column.base + stepX]);
            };
            const auto rowValue = [&](usize stepY) noexcept {
                const int64 left = offsetAt(0, stepY) * (unit - column.rest);
                return column.rest == 0 ? left : left + offsetAt(1, stepY) * column.rest;
            };
            int64 sum = rowValue(0) * (unit - row.rest);
            if (row.rest != 0) {
                sum += rowValue(1) * row.rest;
            }

            const int64 offset = (sum >= 0 ? sum + area / 2 : sum - area / 2) / area;
            uint16& height = heights[y * sizeVerts + x];
            height =
                static_cast<uint16>(math::Clamp(static_cast<int64>(height) + offset, int64{0},
                                                static_cast<int64>(NumericLimits<uint16>::Max())));
        }
    }
}

// 형상 정점마다 가장 가까운 component 정점의 번호를 읽는다.
Result<void> CollisionBuildReadNumbers(Span<const uint8> numbers, int32 componentQuads,
                                       int32 sizeQuads, Array<uint8>& out) noexcept {
    const usize sizeVerts = static_cast<usize>(sizeQuads) + 1;
    const usize mapVerts = static_cast<usize>(componentQuads) + 1;
    if (auto sized = out.TryResize(sizeVerts * sizeVerts); !sized) {
        return sized;
    }

    const auto nearest = [&](usize index) noexcept {
        const CollisionBuildMapAxis axis =
            CollisionBuildMapAxisOf(index, componentQuads, sizeQuads);
        return axis.base + (axis.rest * 2 >= static_cast<int64>(sizeQuads) ? 1u : 0u);
    };
    for (usize y = 0; y < sizeVerts; ++y) {
        const usize mapRow = nearest(y) * mapVerts;
        for (usize x = 0; x < sizeVerts; ++x) {
            out[y * sizeVerts + x] = numbers[mapRow + nearest(x)];
        }
    }

    return Result<void>::Success();
}

// 옮긴 높이가 모두 들어가게 상자를 세로로 넓힌다(지형 local 단위).
void CollisionBuildGrowBox(Span<const uint16> heights, Box<double>& box) noexcept {
    for (const uint16 height : heights) {
        const double local = TerrainHeightCodec::ToLocalHeight(height);
        box.min.z = math::Min(box.min.z, local);
        box.max.z = math::Max(box.max.z, local);
    }
}

// 지형 머티리얼이 바꾸는 값을 out에 넣는다: 옮긴 높이, 번호와 물리 머티리얼 목록.
Result<void> CollisionBuildApplyMap(const TerrainCollisionMap& map,
                                    TerrainCollisionData& out) noexcept {
    const int32 componentQuads = map.ComponentSizeQuads();
    const bool hasSimple = out.simpleCollisionSizeQuads > 0;
    if (map.HeightOffsets().Size() != 0) {
        CollisionBuildMoveHeights(map.HeightOffsets(), componentQuads, out.collisionSizeQuads,
                                  out.heights);
        CollisionBuildGrowBox(out.heights.View(), out.cachedLocalBox);
        if (hasSimple) {
            CollisionBuildMoveHeights(map.HeightOffsets(), componentQuads,
                                      out.simpleCollisionSizeQuads, out.simpleHeights);
            CollisionBuildGrowBox(out.simpleHeights.View(), out.cachedLocalBox);
        }
    }

    out.mapHash = map.Hash();
    if (map.MaterialNumbers().Size() == 0) {
        return Result<void>::Success();
    }

    if (auto copied = out.outputMaterials.TryAppend(map.Materials()); !copied) {
        return copied;
    }

    auto read = CollisionBuildReadNumbers(map.MaterialNumbers(), componentQuads,
                                          out.collisionSizeQuads, out.outputNumbers);
    if (read && hasSimple) {
        read = CollisionBuildReadNumbers(map.MaterialNumbers(), componentQuads,
                                         out.simpleCollisionSizeQuads, out.simpleOutputNumbers);
    }

    return read;
}

// 형상 하나의 정점마다 칸 재질을 정하는 값이다. 없는 것은 빈 span이다.
struct CollisionBuildCellInput {
    int32 sizeQuads = 0;
    Span<const uint8> dominant;
    Span<const uint8> numbers;
};

// 칸 하나의 물리 재질이다(구멍이 아닌 칸). 머티리얼 출력이 있으면 번호로, 없으면 칠 layer로 정한다.
AssetId CollisionBuildCellMaterial(const CollisionBuildCellInput& input, usize vertex,
                                   Span<const CollisionBuildCandidate> candidates,
                                   Span<const AssetId> outputs,
                                   const AssetId& defaultMaterial) noexcept {
    AssetId material{};
    if (input.numbers.Size() != 0) {
        const usize number = input.numbers[vertex];
        material = number != 0 ? outputs[number - 1] : AssetId{};
    } else if (input.dominant.Size() != 0 && input.dominant[vertex] < candidates.Size()) {
        material = candidates[input.dominant[vertex]].physicalMaterial;
    }

    return material.IsNull() ? defaultMaterial : material;
}

// 형상 하나의 칸 재질 번호를 out 뒤에 더하고 새 재질 id를 ids 뒤에 더한다(UE ResolveMaterials —
// 칸 값은 왼쪽 위 정점의 것이고, 재질 번호는 AddUnique 순서).
Result<void> CollisionBuildCellMaterials(const CollisionBuildCellInput& input,
                                         Span<const CollisionBuildCandidate> candidates,
                                         Span<const AssetId> outputs,
                                         const AssetId& defaultMaterial, Array<AssetId>& ids,
                                         Array<uint8>& out) noexcept {
    const usize quads = static_cast<usize>(input.sizeQuads);
    const usize sizeVerts = quads + 1;
    for (usize y = 0; y < quads; ++y) {
        for (usize x = 0; x < quads; ++x) {
            const usize vertex = y * sizeVerts + x;
            const uint8 layer = input.dominant.Size() == 0 ? TerrainCollisionNoDominantLayer
                                                           : input.dominant[vertex];
            const bool isHole = layer < candidates.Size() && candidates[layer].hole;
            uint8 material = HeightfieldHoleMaterial;
            if (!isHole) {
                const AssetId id =
                    CollisionBuildCellMaterial(input, vertex, candidates, outputs, defaultMaterial);
                usize index = ids.Find(id);
                if (index == Array<AssetId>::NotFound) {
                    index = ids.Size();
                    if (index >= TerrainCollisionMaxMaterials) {
                        return Result<void>::Failure(ErrorCode::InvalidArgument);
                    }

                    if (auto pushed = ids.TryPushBack(id); !pushed) {
                        return pushed;
                    }
                }

                material = static_cast<uint8>(index);
            }

            if (auto pushed = out.TryPushBack(material); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// 재질 id마다 물리 값을 푼다. 빈 id는 엔진 기본이고, 읽지 못한 항목도 엔진 기본 값으로 두고
// Warning을 남긴다(메시 슬롯과 같다 — PhysMaterialUnresolved).
Result<void> CollisionBuildResolveMaterials(Span<const AssetId> ids, TerrainCollisionSource& source,
                                            Array<BodyMaterial>& materials) noexcept {
    materials.Clear();
    if (auto reserved = materials.TryReserve(ids.Size()); !reserved) {
        return reserved;
    }

    for (const AssetId& id : ids) {
        BodyMaterial value;
        if (!id.IsNull()) {
            BodyMaterial read;
            ErrorCode failure = ErrorCode::None;
            if (auto found = source.FindBodyMaterial(id, read); !found) {
                failure = found.Error();
            } else if (!IsValidBodyMaterial(read) || read.source != id) {
                failure = ErrorCode::InvalidArgument;
            }

            if (failure == ErrorCode::None) {
                value = read;
            } else {
                Log::Warning(LogTerrainTools,
                             "Terrain collision physical material {Asset} could not be read "
                             "({Error}); the engine default material is used ({Code})",
                             id, ErrorCodeName(failure), DiagPhysMaterialUnresolved);
            }
        }

        if (auto pushed = materials.TryPushBack(value); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// out의 우세 layer와 번호에서 칸 재질(복잡 다음 단순 — UE :1303–1307)과 재질 테이블을 만든다.
// layers는 componentLayerInfos와 같은 순서다.
Result<void> CollisionBuildMaterials(Span<const CollisionBuildCandidate> layers,
                                     const AssetId& defaultMaterial, TerrainCollisionSource& source,
                                     TerrainCollisionData& out) noexcept {
    out.cellMaterials.Clear();
    if (auto reserved =
            out.cellMaterials.TryReserve(out.ComplexCellCount() + out.SimpleCellCount());
        !reserved) {
        return reserved;
    }

    Array<AssetId> ids(TerrainAllocator());
    const CollisionBuildCellInput complex{out.collisionSizeQuads, out.dominantLayers.View(),
                                          out.outputNumbers.View()};
    if (auto resolved = CollisionBuildCellMaterials(complex, layers, out.outputMaterials.View(),
                                                    defaultMaterial, ids, out.cellMaterials);
        !resolved) {
        return resolved;
    }

    if (out.simpleCollisionSizeQuads > 0) {
        const CollisionBuildCellInput simple{out.simpleCollisionSizeQuads,
                                             out.simpleDominantLayers.View(),
                                             out.simpleOutputNumbers.View()};
        if (auto resolved = CollisionBuildCellMaterials(simple, layers, out.outputMaterials.View(),
                                                        defaultMaterial, ids, out.cellMaterials);
            !resolved) {
            return resolved;
        }
    }

    return CollisionBuildResolveMaterials(ids.View(), source, out.materials);
}

} // namespace

int32 TerrainCollisionBuild::MaxMipLevel(const TerrainComponentTexels& texels) noexcept {
    if (texels.MipCount() < 1) {
        return 0;
    }

    TerrainSizing sizing;
    sizing.subsectionSizeQuads = texels.SubsectionSizeQuads();
    sizing.numSubsections = texels.NumSubsections();
    return sizing.MaxLod();
}

TerrainCollisionSizes TerrainCollisionBuild::Sizes(const TerrainComponentTexels& texels,
                                                   int32 collisionMipLevel,
                                                   int32 simpleCollisionMipLevel) noexcept {
    TerrainCollisionSizes sizes;
    if (texels.MipCount() < 1) {
        // 형상이 없으니 배율도 0이다(기본값 1은 유효한 형상 값이다).
        sizes.collisionScale = 0.0f;
        return sizes;
    }

    const int32 maxMip = MaxMipLevel(texels);
    sizes.collisionMipLevel = math::Clamp(collisionMipLevel, 0, maxMip);
    sizes.simpleCollisionMipLevel = math::Clamp(simpleCollisionMipLevel, 0, maxMip);
    const auto sizeQuads = [&texels](int32 mip) noexcept {
        return texels.NumSubsections() * ((texels.SubsectionTexels() >> mip) - 1);
    };

    sizes.collisionSizeQuads = sizeQuads(sizes.collisionMipLevel);
    sizes.simpleCollisionSizeQuads = sizes.simpleCollisionMipLevel > sizes.collisionMipLevel
                                         ? sizeQuads(sizes.simpleCollisionMipLevel)
                                         : 0;
    const int32 componentSizeQuads = texels.NumSubsections() * texels.SubsectionSizeQuads();
    sizes.collisionScale =
        static_cast<float>(componentSizeQuads) / static_cast<float>(sizes.collisionSizeQuads);
    return sizes;
}

Result<void> TerrainCollisionBuild::Build(const TerrainCollisionBuildInput& input,
                                          TerrainCollisionSource& source,
                                          TerrainCollisionData& out) noexcept {
    const TerrainComponentTexels& texels = input.texels;
    if (texels.MipCount() < 1 || input.heightmapMipChain.Size() != texels.MipChainByteSize()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (input.map != nullptr &&
        input.map->ComponentSizeQuads() != texels.NumSubsections() * texels.SubsectionSizeQuads()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 후보 layer와 그 값(UE UpdateCollisionLayerData :1932–1956 — layer info가 있는 할당만,
    // 순서대로).
    const usize vertexCount = texels.VertexCount();
    Array<CollisionBuildCandidate> candidates(TerrainAllocator());
    for (const TerrainCollisionLayerWeights& layer : input.layers) {
        if (layer.layerInfo.IsNull()) {
            continue;
        }

        if (layer.weights.Size() != vertexCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 우세 layer 번호는 uint8이고 255는 "없음"이라 후보는 254개까지다(TerrainCollisionData
        // 규칙). 소스에 묻기 전에 확인한다.
        if (candidates.Size() == TerrainCollisionMaxLayerInfos) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        CollisionBuildCandidate candidate;
        candidate.layerInfo = layer.layerInfo;
        candidate.weights = layer.weights;
        candidate.hole = layer.layerInfo == EngineTerrainHoleLayerId;
        if (!candidate.hole) {
            TerrainCollisionLayer values;
            if (auto found = source.FindLayer(layer.layerInfo, values); !found) {
                return found;
            }

            const float minimum = values.minimumCollisionRelevanceWeight;
            if (!math::IsFinite(minimum) || minimum < 0.0f || minimum > 1.0f) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            candidate.minimumWeight = static_cast<uint8>(minimum * CollisionBuildWeightScale);
            candidate.physicalMaterial = values.physicalMaterial;
        }

        if (auto pushed = candidates.TryPushBack(candidate); !pushed) {
            return pushed;
        }
    }

    const TerrainCollisionSizes sizes =
        Sizes(texels, input.collisionMipLevel, input.simpleCollisionMipLevel);
    const bool simple = sizes.simpleCollisionSizeQuads > 0;
    out.collisionSizeQuads = sizes.collisionSizeQuads;
    out.collisionScale = sizes.collisionScale;
    out.simpleCollisionSizeQuads = sizes.simpleCollisionSizeQuads;
    out.cachedLocalBox = input.cachedLocalBox;
    out.componentLayerInfos.Clear();
    out.dominantLayers.Clear();
    out.simpleHeights.Clear();
    out.simpleDominantLayers.Clear();
    out.outputMaterials.Clear();
    out.outputNumbers.Clear();
    out.simpleOutputNumbers.Clear();
    out.mapHash = ContentHash{};
    out.cellMaterials.Clear();
    out.materials.Clear();

    CollisionBuildShapeWeights complexShape(TerrainAllocator());
    CollisionBuildShapeWeights simpleShape(TerrainAllocator());
    complexShape.shape = {sizes.collisionMipLevel, sizes.collisionSizeQuads};
    simpleShape.shape = {sizes.simpleCollisionMipLevel, sizes.simpleCollisionSizeQuads};
    if (auto mapped =
            CollisionBuildVertexTexels(texels, complexShape.shape, complexShape.vertexTexels);
        !mapped) {
        return mapped;
    }

    if (auto read = CollisionBuildHeights(texels, input.heightmapMipChain, sizes.collisionMipLevel,
                                          complexShape.vertexTexels.View(), out.heights);
        !read) {
        return read;
    }

    if (simple) {
        if (auto mapped =
                CollisionBuildVertexTexels(texels, simpleShape.shape, simpleShape.vertexTexels);
            !mapped) {
            return mapped;
        }

        if (auto read = CollisionBuildHeights(texels, input.heightmapMipChain,
                                              sizes.simpleCollisionMipLevel,
                                              simpleShape.vertexTexels.View(), out.simpleHeights);
            !read) {
            return read;
        }
    }

    if (input.map != nullptr) {
        if (auto applied = CollisionBuildApplyMap(*input.map, out); !applied) {
            return applied;
        }
    }

    // 후보가 없으면 테이블과 우세 layer를 비운다(UE :1958–1963).
    if (!candidates.IsEmpty()) {
        CollisionBuildShapeWeights* shapes[CollisionBuildMaxShapes] = {&complexShape, &simpleShape};
        const usize shapeCount = simple ? CollisionBuildMaxShapes : CollisionBuildComplexShapes;
        if (auto read = CollisionBuildReadWeights(
                texels, candidates.View(),
                Span<CollisionBuildShapeWeights* const>(shapes, shapeCount));
            !read) {
            return read;
        }

        if (auto decided =
                CollisionBuildDominant(candidates.View(), complexShape, out.dominantLayers);
            !decided) {
            return decided;
        }

        if (simple) {
            if (auto decided = CollisionBuildDominant(candidates.View(), simpleShape,
                                                      out.simpleDominantLayers);
                !decided) {
                return decided;
            }
        }

        if (auto reserved = out.componentLayerInfos.TryReserve(candidates.Size()); !reserved) {
            return reserved;
        }

        for (const CollisionBuildCandidate& candidate : candidates) {
            if (auto pushed = out.componentLayerInfos.TryPushBack(candidate.layerInfo); !pushed) {
                return pushed;
            }
        }
    }

    if (auto resolved =
            CollisionBuildMaterials(candidates.View(), input.defaultPhysicalMaterial, source, out);
        !resolved) {
        return resolved;
    }

    return out.Validate();
}

Result<void> TerrainCollisionBuild::RebuildMaterials(TerrainCollisionData& data,
                                                     const AssetId& defaultPhysicalMaterial,
                                                     TerrainCollisionSource& source) noexcept {
    if (auto valid = data.Validate(); !valid) {
        return valid;
    }

    Array<CollisionBuildCandidate> layers(TerrainAllocator());
    for (const AssetId& layerInfo : data.componentLayerInfos) {
        CollisionBuildCandidate layer;
        layer.layerInfo = layerInfo;
        layer.hole = layerInfo == EngineTerrainHoleLayerId;
        if (!layer.hole) {
            TerrainCollisionLayer values;
            if (auto found = source.FindLayer(layerInfo, values); !found) {
                return found;
            }

            layer.physicalMaterial = values.physicalMaterial;
        }

        if (auto pushed = layers.TryPushBack(layer); !pushed) {
            return pushed;
        }
    }

    if (auto resolved =
            CollisionBuildMaterials(layers.View(), defaultPhysicalMaterial, source, data);
        !resolved) {
        return resolved;
    }

    return data.Validate();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
