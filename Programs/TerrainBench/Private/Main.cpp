#include "CookedBench.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Hash/Fnv1a.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <Launch/EntryPoint.h>
#include <Platform/Clock.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <Terrain/Query/TerrainHeightQuery.h>
#include <Terrain/Query/TerrainHeightQueryComponent.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/RenderData/TerrainWeightmapLayout.h>
#include <stdio.h>

// 지형 편집 비용 측정 도구다(Docs/Design/Terrain 12.5절, TN1f). Development 빌드로 잰다. 지형은
// component 크기 63 quad(정점 64²), edit layer 넷(아래부터 표준 셋, 맨 위 spline —
// LegacyAlphaBlend와 height alpha 평면), 칠 layer 여덟(FinalWeightBlending
// 여섯·PremultipliedAlphaBlending 하나·구멍 하나 — edit layer마다 평면 여덟)이다.
// - brush: 2 × 2 component에서 네 component가 만나는 모서리 중심 41 × 41 정점 사각형에 붓을 한 번
//   적용한다(TerrainEditData로 맨 위 표준 layer). UE처럼 조각 붓은 heightmap만, 칠 붓은 weightmap만
//   다시 병합한다(UE ELandscapeLayerUpdateMode의 Update_Heightmap_*·Update_Weightmap_*).
//   - sculpt: 합성 읽기와 layer 읽기 → 값 바꾸기 → 쓰기 → 걸친 component 넷의 높이 병합·법선(네
//     component 묶음 격자).
//   - paint: 칠 layer 하나 weight 읽기 → 값 바꾸기 → 쓰기 → 걸친 component 넷의 weight 병합(다른
//     칠 layer 맞춤은 TN8이라 빠진다).
//   라운드마다 올리기·내리기를 번갈아 한다.
// - merge: 8 × 8 component(505² 정점)의 높이 병합·법선(지형 전체 격자)·weight 병합.
// - layout: 256 × 256 component 묶음의 weightmap channel 배치(모두 layer 3개 / layer 1·3개 바둑판 /
//   4칸마다 하나씩 놓인 component의 layer 1·3개 바둑판).
// - ray: 8 × 8 component 지형의 RayCast(위에서 45도 비스듬히 / 기울기 2%로 거의 수평) ray 한 개
// 시간. 구간마다 라운드 값의 중앙값을 찍는다.
//
// - cooked: 쿠킹한 지형 텍스처의 크기와 레벨을 올릴 때 푸는 시간(CookedBench.h).
//
// 사용: TerrainBench [--brush N] [--merge N] [--layout N] [--ray-rounds N] [--rays N] [--cooked N]
//                    [--cooked-heights <파일> [--cooked-weights <파일>]...]
//   --brush: 붓 종류마다 적용 라운드 수(기본 200), --merge: 지형 전체 병합 라운드 수(기본 10),
//   --layout: 배치 경우마다 라운드 수(기본 5), --ray-rounds: ray 종류마다 라운드 수(기본 5),
//   --rays: 라운드마다 ray 수(기본 20000), --cooked: 푸는 라운드 수(기본 20). 0이면 그 측정을
//   건너뛴다(최대 MaxRounds).
//   --cooked-heights, --cooked-weights: 재는 지형의 높이(16 bit)와 칠 layer마다의 weight(8 bit)
//   파일이다. 한 변 1009 정점, 행 우선이다. 주지 않으면 만든 언덕으로 잰다.
namespace rocks::terrain_bench {

namespace {

constexpr int32 ComponentQuads = 63;
constexpr int32 ComponentSide = ComponentQuads + 1;
constexpr usize ComponentVertexCount = static_cast<usize>(ComponentSide) * ComponentSide;
constexpr int32 EditLayerCount = 4;
constexpr int32 SplineLayer = EditLayerCount - 1;
// 붓이 쓰는 맨 위 표준 layer다.
constexpr int32 BrushLayer = SplineLayer - 1;
constexpr int32 PaintLayerCount = 8;
constexpr int32 HoleLayer = PaintLayerCount - 1;
constexpr int32 PremultipliedLayer = HoleLayer - 1;
constexpr int32 BrushComponentsPerSide = 2;
// 붓 사각형 반쪽 폭(정점) — 41 × 41 정점이다.
constexpr int32 BrushHalfExtent = 20;
constexpr int32 BrushSide = 2 * BrushHalfExtent + 1;
// 붓 중심에서 한 번에 올리거나 내리는 16 bit 높이와 8 bit weight다.
constexpr double BrushStrength = 64.0;
constexpr uint8 PaintStrength = 32;
constexpr int32 MergeComponentsPerSide = 8;
constexpr int32 LayoutComponentsPerSide = TerrainSizing::MaxComponentsPerSide;
constexpr int32 SparseStride = 4;
constexpr uint8 LayoutWeight = 128;
constexpr double ActorScale = 100.0;
// 기본 지형 모양: 두 축 sin·cos 언덕의 진폭·진동수(16 bit 높이·정점당 radian)와 잡음 폭이다.
constexpr double HillAmplitude = 3000.0;
constexpr double HillFrequencyX = 0.031;
constexpr double HillFrequencyY = 0.027;
constexpr uint32 BaseNoiseRange = 129;
constexpr uint32 DetailNoiseRange = 513;
constexpr double RidgeAmplitude = 500.0;
constexpr double RidgeFrequency = 0.1;
// spline layer: 대각선 띠(주기 RoadPeriod 정점, 반폭 RoadHalfWidth)를 RoadLift만큼 올린다.
constexpr int32 RoadPeriod = 96;
constexpr int32 RoadHalfWidth = 8;
constexpr int32 RoadLift = 1000;
// 구멍 layer weight를 칠하는 정점 비율(1/HoleOneIn)이다.
constexpr uint32 HoleOneIn = 50;
constexpr uint8 HoleWeight = 255;
// ray 종류별 시작 높이와 아래 방향 성분(수평 성분 길이 1 대비)이다. 비스듬한 ray는 최고 로컬 높이
// 위 ObliqueStartLift cm에서, 거의 수평인 ray는 시작점 지면 위 GrazingStartLift cm(scale 100이면
// 1 m — 붓 trace처럼 지면을 따라 멀리 가다 맞는다)에서 출발한다.
constexpr double ObliqueStartLift = 10.0;
constexpr double GrazingStartLift = 1.0;
constexpr double ObliqueDownward = 1.0;
constexpr double GrazingDownward = 0.02;
constexpr double MicrosecondsPerMillisecond = 1000.0;
constexpr double Percent = 100.0;
constexpr uint32 DefaultBrushRounds = 200;
constexpr uint32 DefaultMergeRounds = 10;
constexpr uint32 DefaultLayoutRounds = 5;
constexpr uint32 DefaultRayRounds = 5;
constexpr uint32 DefaultRaysPerRound = 20000;
constexpr uint32 DefaultCookedRounds = 20;
constexpr usize MaxCookedWeightFiles = 32;
constexpr uint32 MaxRounds = 100000;
constexpr double BrushBudgetMs = 4.0;
constexpr double MergeBudgetMs = 200.0;
constexpr double NanosecondsPerMillisecond = 1.0e6;
constexpr Guid EditLayerGuids[EditLayerCount] = {{1, 1}, {2, 2}, {3, 3}, {4, 4}};

enum class BenchStatus : int {
    Ok = 0,
    Usage = 1,
    Failed = 2
};

BenchStatus Fail(const char* what, ErrorCode error) noexcept {
    printf("TerrainBench: %s: %s\n", what, ErrorCodeName(error));
    return BenchStatus::Failed;
}

uint64 Now() noexcept {
    return platform::MonotonicNanoseconds();
}

// 정점 좌표와 salt로 고른 32 bit 값이다(측정 입력용 — 같은 입력이면 늘 같다).
uint32 BenchHash(int32 x, int32 y, uint32 salt) noexcept {
    uint32 hash = static_cast<uint32>(x) * 0x8DA6B343u ^ static_cast<uint32>(y) * 0xD8163841u ^
                  (salt + 1u) * 0xCB1AB31Fu;
    hash ^= hash >> 15;
    hash *= 0x2C1B3C6Du;
    hash ^= hash >> 12;
    hash *= 0x297A2D39u;
    hash ^= hash >> 15;
    return hash;
}

uint16 BenchClampHeight(double value) noexcept {
    const double clamped =
        math::Clamp(value, 0.0, static_cast<double>(NumericLimits<uint16>::Max()));
    return static_cast<uint16>(clamped + 0.5);
}

int32 BenchAbs(int32 value) noexcept {
    return value < 0 ? -value : value;
}

double BenchMilliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) / NanosecondsPerMillisecond;
}

// 표본을 정렬해 중앙값(짝수 개면 가운데 둘의 평균)을 ms로 돌려준다.
double MedianMilliseconds(Array<uint64>& samples) noexcept {
    if (samples.IsEmpty()) {
        return 0.0;
    }

    samples.Sort();
    const usize middle = samples.Size() / 2;
    if (samples.Size() % 2 != 0) {
        return BenchMilliseconds(samples[middle]);
    }

    return (BenchMilliseconds(samples[middle - 1]) + BenchMilliseconds(samples[middle])) / 2.0;
}

// 측정 지형이다. components는 행 우선(cy 바깥, cx 안)이다.
struct BenchTerrain {
    int32 componentsPerSide = 0;
    Array<TerrainComponentEditData> components{TerrainAllocator()};
    Array<TerrainEditComponent> editComponents{TerrainAllocator()};
    TerrainEditLayerState layers[EditLayerCount];
    TerrainPaintLayerBlend paints[PaintLayerCount];

    TerrainComponentEditData& At(int32 cx, int32 cy) noexcept {
        return components[static_cast<usize>(cy * componentsPerSide + cx)];
    }
};

// 병합 작업 공간이다(라운드 사이에 다시 쓴다).
struct MergeScratch {
    Array<uint8> weights{TerrainAllocator()};
    Array<uint16> gridHeights{TerrainAllocator()};
    Array<uint8> gridNormalX{TerrainAllocator()};
    Array<uint8> gridNormalY{TerrainAllocator()};
};

uint16 BaseHeight(int32 x, int32 y) noexcept {
    const double hills = HillAmplitude * math::Sin(static_cast<double>(x) * HillFrequencyX) *
                         math::Cos(static_cast<double>(y) * HillFrequencyY);
    const double noise = static_cast<double>(BenchHash(x, y, 0) % BaseNoiseRange) -
                         static_cast<double>(BaseNoiseRange / 2);
    return BenchClampHeight(TerrainHeightCodec::MidValue + hills + noise);
}

// edit layer 하나의 (x, y) 정점 상대 높이(16 bit)다.
uint16 LayerHeight(int32 layer, int32 x, int32 y) noexcept {
    switch (layer) {
    case 0:
        return BaseHeight(x, y);
    case 1:
        return BenchClampHeight(TerrainHeightCodec::MidValue +
                                static_cast<double>(BenchHash(x, y, 1) % DetailNoiseRange) -
                                static_cast<double>(DetailNoiseRange / 2));
    case 2:
        return BenchClampHeight(TerrainHeightCodec::MidValue +
                                RidgeAmplitude *
                                    math::Sin(static_cast<double>(x) * RidgeFrequency));
    default:
        return BenchClampHeight(TerrainHeightCodec::MidValue + RoadLift);
    }
}

// spline layer 띠의 alpha(0–1)다.
float RoadAlpha(int32 x, int32 y) noexcept {
    const int32 distance = BenchAbs((x + y) % RoadPeriod - RoadPeriod / 2);
    if (distance >= RoadHalfWidth) {
        return 0.0f;
    }

    return 1.0f - static_cast<float>(distance) / static_cast<float>(RoadHalfWidth);
}

// 칠 layer weight다(구멍 layer는 드문드문 255, 나머지는 잡음 — 위 layer일수록 약하다).
uint8 PaintWeight(int32 layer, int32 paint, int32 x, int32 y) noexcept {
    const uint32 hash = BenchHash(x, y, static_cast<uint32>(16 + layer * PaintLayerCount + paint));
    if (paint == HoleLayer) {
        return hash % HoleOneIn == 0 ? HoleWeight : 0;
    }

    return static_cast<uint8>((hash & NumericLimits<uint8>::Max()) >> layer);
}

Result<void> FillComponent(BenchTerrain& terrain, TerrainComponentEditData& data, int32 cx,
                           int32 cy) noexcept {
    const int32 originX = cx * ComponentQuads;
    const int32 originY = cy * ComponentQuads;
    for (int32 layerIndex = 0; layerIndex < EditLayerCount; ++layerIndex) {
        auto added = data.TryAddLayer(EditLayerGuids[layerIndex]);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        TerrainEditLayerData& layer = *added.Value();
        if (layerIndex == SplineLayer) {
            if (auto resized = layer.heightAlpha.TryResize(ComponentVertexCount); !resized) {
                return resized;
            }
        }

        for (int32 y = 0; y < ComponentSide; ++y) {
            for (int32 x = 0; x < ComponentSide; ++x) {
                const usize index = static_cast<usize>(y * ComponentSide + x);
                layer.heights[index] = LayerHeight(layerIndex, originX + x, originY + y);
                if (layerIndex == SplineLayer) {
                    layer.heightAlpha[index] = TerrainAlphaCodec::Pack(
                        RoadAlpha(originX + x, originY + y), TerrainAlphaCodec::FlagAlphaBlend);
                }
            }
        }

        for (int32 paint = 0; paint < PaintLayerCount; ++paint) {
            auto weights =
                layer.TryAddWeights(terrain.paints[paint].layerInfo, ComponentVertexCount);
            if (!weights) {
                return Result<void>::Failure(weights.Error());
            }

            Array<uint8>& plane = weights.Value()->weights;
            for (int32 y = 0; y < ComponentSide; ++y) {
                for (int32 x = 0; x < ComponentSide; ++x) {
                    plane[static_cast<usize>(y * ComponentSide + x)] =
                        PaintWeight(layerIndex, paint, originX + x, originY + y);
                }
            }
        }
    }

    for (int32 paint = 0; paint < PaintLayerCount; ++paint) {
        TerrainMergedWeights merged;
        merged.layerInfo = terrain.paints[paint].layerInfo;
        if (auto resized = merged.weights.TryResize(ComponentVertexCount); !resized) {
            return resized;
        }

        if (auto pushed = data.merged.weights.TryPushBack(Move(merged)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> BuildTerrain(int32 componentsPerSide, BenchTerrain& terrain) noexcept {
    terrain.componentsPerSide = componentsPerSide;
    for (int32 layer = 0; layer < EditLayerCount; ++layer) {
        terrain.layers[layer].layerGuid = EditLayerGuids[layer];
    }

    terrain.layers[SplineLayer].heightBlendMode = TerrainHeightBlendMode::LegacyAlphaBlend;
    for (int32 paint = 0; paint < PaintLayerCount; ++paint) {
        TerrainPaintLayerBlend& blend = terrain.paints[paint];
        blend.layerInfo = AssetId{Guid{100, static_cast<uint64>(paint + 1)}};
        blend.blendMethod = paint == PremultipliedLayer
                                ? TerrainLayerBlendMethod::PremultipliedAlphaBlending
                                : TerrainLayerBlendMethod::FinalWeightBlending;
    }

    terrain.paints[HoleLayer].blendMethod = TerrainLayerBlendMethod::None;
    terrain.paints[HoleLayer].hole = true;
    const usize count = static_cast<usize>(componentsPerSide) * componentsPerSide;
    if (auto reserved = terrain.components.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = terrain.editComponents.TryReserve(count); !reserved) {
        return reserved;
    }

    for (int32 cy = 0; cy < componentsPerSide; ++cy) {
        for (int32 cx = 0; cx < componentsPerSide; ++cx) {
            auto created = TerrainComponentEditData::TryCreate(ComponentQuads);
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            if (auto pushed = terrain.components.TryPushBack(Move(created.Value())); !pushed) {
                return pushed;
            }

            if (auto filled = FillComponent(terrain, terrain.components.Last(), cx, cy); !filled) {
                return filled;
            }
        }
    }

    // 원천 배열이 다 찬 뒤에 주소를 잡는다(더 늘지 않는다).
    for (int32 cy = 0; cy < componentsPerSide; ++cy) {
        for (int32 cx = 0; cx < componentsPerSide; ++cx) {
            TerrainEditComponent component;
            component.sectionBase = IntVec2(cx * ComponentQuads, cy * ComponentQuads);
            component.data = &terrain.At(cx, cy);
            if (auto pushed = terrain.editComponents.TryPushBack(component); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MergeComponentHeights(const BenchTerrain& terrain,
                                   TerrainComponentEditData& data) noexcept {
    TerrainHeightMergeLayer layers[EditLayerCount];
    for (int32 index = 0; index < EditLayerCount; ++index) {
        const TerrainEditLayerData& layer = data.layers[static_cast<usize>(index)];
        const TerrainEditLayerState& state = terrain.layers[index];
        layers[index].heights = layer.heights.View();
        layers[index].heightAlpha = layer.heightAlpha.View();
        layers[index].blendMode = state.heightBlendMode;
        layers[index].alpha = state.heightAlpha;
        layers[index].visible = state.visible;
    }

    return TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers),
                                      data.merged.heights.View());
}

Result<void> MergeComponentWeights(const BenchTerrain& terrain, TerrainComponentEditData& data,
                                   MergeScratch& scratch) noexcept {
    TerrainWeightMergePlane planes[EditLayerCount][PaintLayerCount];
    TerrainWeightMergeLayer layers[EditLayerCount];
    for (int32 index = 0; index < EditLayerCount; ++index) {
        const TerrainEditLayerData& layer = data.layers[static_cast<usize>(index)];
        for (int32 paint = 0; paint < PaintLayerCount; ++paint) {
            const TerrainEditLayerWeights* weights =
                layer.FindWeights(terrain.paints[paint].layerInfo);
            if (weights != nullptr) {
                planes[index][paint].weights = weights->weights.View();
                planes[index][paint].alpha = weights->alpha.View();
            }
        }

        layers[index].planes = Span<const TerrainWeightMergePlane>(planes[index]);
        layers[index].visible = terrain.layers[index].visible;
    }

    const usize outputSize = ComponentVertexCount * PaintLayerCount;
    if (auto resized = scratch.weights.TryResize(outputSize); !resized) {
        return resized;
    }

    auto merged = TerrainMerge::MergeWeights(Span<const TerrainPaintLayerBlend>(terrain.paints),
                                             Span<const TerrainWeightMergeLayer>(layers),
                                             ComponentVertexCount, scratch.weights.View());
    if (!merged) {
        return merged;
    }

    for (int32 paint = 0; paint < PaintLayerCount; ++paint) {
        Array<uint8>& plane = data.merged.weights[static_cast<usize>(paint)].weights;
        const uint8* source =
            scratch.weights.Data() + static_cast<usize>(paint) * ComponentVertexCount;
        for (usize index = 0; index < ComponentVertexCount; ++index) {
            plane[index] = source[index];
        }
    }

    return Result<void>::Success();
}

// (cx0, cy0)부터 count × count component의 병합 높이를 한 격자에 모아 법선을 구하고 component에
// 되돌려 쓴다.
Result<void> ComputeRegionNormals(BenchTerrain& terrain, int32 cx0, int32 cy0, int32 count,
                                  MergeScratch& scratch) noexcept {
    const int32 side = count * ComponentQuads + 1;
    const usize gridCount = static_cast<usize>(side) * side;
    if (auto resized = scratch.gridHeights.TryResize(gridCount); !resized) {
        return resized;
    }

    if (auto resized = scratch.gridNormalX.TryResize(gridCount); !resized) {
        return resized;
    }

    if (auto resized = scratch.gridNormalY.TryResize(gridCount); !resized) {
        return resized;
    }

    for (int32 cy = 0; cy < count; ++cy) {
        for (int32 cx = 0; cx < count; ++cx) {
            const TerrainComponentEditData& data = terrain.At(cx0 + cx, cy0 + cy);
            for (int32 y = 0; y < ComponentSide; ++y) {
                const usize row = static_cast<usize>(cy * ComponentQuads + y) * side +
                                  static_cast<usize>(cx * ComponentQuads);
                for (int32 x = 0; x < ComponentSide; ++x) {
                    scratch.gridHeights[row + static_cast<usize>(x)] =
                        data.merged.heights[static_cast<usize>(y * ComponentSide + x)];
                }
            }
        }
    }

    TerrainNormalGrid grid;
    grid.width = side;
    grid.height = side;
    grid.originX = cx0 * ComponentQuads;
    grid.originY = cy0 * ComponentQuads;
    grid.heights = scratch.gridHeights.View();
    grid.scale = Vec3d(ActorScale, ActorScale, ActorScale);
    auto computed = TerrainMerge::ComputeNormals(grid, 0, 0, side, side, scratch.gridNormalX.View(),
                                                 scratch.gridNormalY.View());
    if (!computed) {
        return computed;
    }

    for (int32 cy = 0; cy < count; ++cy) {
        for (int32 cx = 0; cx < count; ++cx) {
            TerrainComponentEditData& data = terrain.At(cx0 + cx, cy0 + cy);
            for (int32 y = 0; y < ComponentSide; ++y) {
                const usize row = static_cast<usize>(cy * ComponentQuads + y) * side +
                                  static_cast<usize>(cx * ComponentQuads);
                for (int32 x = 0; x < ComponentSide; ++x) {
                    const usize target = static_cast<usize>(y * ComponentSide + x);
                    data.merged.normalX[target] = scratch.gridNormalX[row + static_cast<usize>(x)];
                    data.merged.normalY[target] = scratch.gridNormalY[row + static_cast<usize>(x)];
                }
            }
        }
    }

    return Result<void>::Success();
}

// 병합할 부분이다.
enum class MergeScope : uint8 {
    Heights,
    Weights,
    All
};

// 구간마다 라운드 값을 모은다.
struct MergeSegments {
    Array<uint64> heights{TerrainAllocator()};
    Array<uint64> normals{TerrainAllocator()};
    Array<uint64> weights{TerrainAllocator()};
};

// (cx0, cy0)부터 count × count component의 scope 부분을 병합하고 구간 시간을 더한다.
Result<void> MergeRegion(BenchTerrain& terrain, int32 cx0, int32 cy0, int32 count, MergeScope scope,
                         MergeScratch& scratch, MergeSegments& segments) noexcept {
    if (scope != MergeScope::Weights) {
        const uint64 start = Now();
        for (int32 cy = cy0; cy < cy0 + count; ++cy) {
            for (int32 cx = cx0; cx < cx0 + count; ++cx) {
                if (auto merged = MergeComponentHeights(terrain, terrain.At(cx, cy)); !merged) {
                    return merged;
                }
            }
        }

        const uint64 heightsDone = Now();
        if (auto normals = ComputeRegionNormals(terrain, cx0, cy0, count, scratch); !normals) {
            return normals;
        }

        const uint64 normalsDone = Now();
        if (auto pushed = segments.heights.TryPushBack(heightsDone - start); !pushed) {
            return pushed;
        }

        if (auto pushed = segments.normals.TryPushBack(normalsDone - heightsDone); !pushed) {
            return pushed;
        }
    }

    if (scope != MergeScope::Heights) {
        const uint64 start = Now();
        for (int32 cy = cy0; cy < cy0 + count; ++cy) {
            for (int32 cx = cx0; cx < cx0 + count; ++cx) {
                if (auto merged = MergeComponentWeights(terrain, terrain.At(cx, cy), scratch);
                    !merged) {
                    return merged;
                }
            }
        }

        if (auto pushed = segments.weights.TryPushBack(Now() - start); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 병합 결과(높이·법선·weight) 전체의 FNV-1a 32 bit 값이다. 병합 구현을 바꿔도 결과가 같은지
// 측정 사이에 비교한다.
uint32 MergedChecksum(const BenchTerrain& terrain) noexcept {
    uint32 hash = Fnv1a32OffsetBasis;
    const auto mix = [&hash](uint32 value) noexcept { hash = (hash ^ value) * Fnv1a32Prime; };

    for (const TerrainComponentEditData& data : terrain.components) {
        for (const uint16 height : data.merged.heights) {
            mix(height);
        }

        for (usize index = 0; index < data.merged.normalX.Size(); ++index) {
            mix(data.merged.normalX[index]);
            mix(data.merged.normalY[index]);
        }

        for (const TerrainMergedWeights& weights : data.merged.weights) {
            for (const uint8 weight : weights.weights) {
                mix(weight);
            }
        }
    }

    return hash;
}

enum class BrushKind : uint8 {
    Sculpt,
    Paint
};

// 붓 한 번의 값 바꾸기: 원뿔 붓(중심에서 멀수록 약하다)으로 sign 방향 strength만큼 옮긴다.
double BrushFalloff(int32 x, int32 y) noexcept {
    const double dx = static_cast<double>(x - BrushHalfExtent);
    const double dy = static_cast<double>(y - BrushHalfExtent);
    return math::Max(0.0, 1.0 - math::Sqrt(dx * dx + dy * dy) / (BrushHalfExtent + 1.0));
}

// 조각 붓 값: 합성 높이가 0–65535 안에 머물도록 layer 값을 고친다.
void SculptBrushValues(double sign, Span<const uint16> combined, Span<uint16> layer) noexcept {
    for (int32 y = 0; y < BrushSide; ++y) {
        for (int32 x = 0; x < BrushSide; ++x) {
            const usize index = static_cast<usize>(y * BrushSide + x);
            const double target =
                static_cast<double>(combined[index]) + sign * BrushStrength * BrushFalloff(x, y);
            const double delta = static_cast<double>(BenchClampHeight(target)) -
                                 static_cast<double>(combined[index]);
            layer[index] = BenchClampHeight(static_cast<double>(layer[index]) + delta);
        }
    }
}

// 칠 붓 값: weight를 0–255 안에서 옮긴다.
void PaintBrushValues(double sign, Span<uint8> weights) noexcept {
    for (int32 y = 0; y < BrushSide; ++y) {
        for (int32 x = 0; x < BrushSide; ++x) {
            const usize index = static_cast<usize>(y * BrushSide + x);
            const double moved = static_cast<double>(weights[index]) +
                                 sign * static_cast<double>(PaintStrength) * BrushFalloff(x, y);
            weights[index] = static_cast<uint8>(
                math::Clamp(moved, 0.0, static_cast<double>(NumericLimits<uint8>::Max())) + 0.5);
        }
    }
}

BenchStatus MeasureBrush(uint32 rounds, BrushKind kind) noexcept {
    BenchTerrain terrain;
    if (auto built = BuildTerrain(BrushComponentsPerSide, terrain); !built) {
        return Fail("brush terrain", built.Error());
    }

    TerrainDiscardChangeSink sink;
    auto edit = TerrainEditData::Create(ComponentQuads, terrain.editComponents.View(),
                                        Span<const TerrainEditLayerState>(terrain.layers), sink);
    if (!edit) {
        return Fail("brush edit data", edit.Error());
    }

    MergeScratch scratch;
    MergeSegments warm;
    if (auto merged =
            MergeRegion(terrain, 0, 0, BrushComponentsPerSide, MergeScope::All, scratch, warm);
        !merged) {
        return Fail("brush first merge", merged.Error());
    }

    const usize brushCount = static_cast<usize>(BrushSide) * BrushSide;
    Array<uint16> combined{TerrainAllocator()};
    Array<uint16> layer{TerrainAllocator()};
    Array<uint8> weights{TerrainAllocator()};
    if (!combined.TryResize(brushCount) || !layer.TryResize(brushCount) ||
        !weights.TryResize(brushCount)) {
        return Fail("brush buffers", ErrorCode::OutOfMemory);
    }

    // 네 component가 만나는 정점(63, 63)이 중심이다.
    const IntVec2 center(ComponentQuads, ComponentQuads);
    const TerrainVertexRect rect{center - IntVec2(BrushHalfExtent, BrushHalfExtent),
                                 center + IntVec2(BrushHalfExtent, BrushHalfExtent)};
    const Guid& brushLayer = EditLayerGuids[BrushLayer];
    const AssetId& paintLayer = terrain.paints[0].layerInfo;
    const MergeScope scope = kind == BrushKind::Sculpt ? MergeScope::Heights : MergeScope::Weights;
    Array<uint64> reads{TerrainAllocator()};
    Array<uint64> writes{TerrainAllocator()};
    Array<uint64> totals{TerrainAllocator()};
    MergeSegments segments;
    for (uint32 round = 0; round < rounds; ++round) {
        const double sign = round % 2 == 0 ? 1.0 : -1.0;
        const uint64 start = Now();
        if (kind == BrushKind::Sculpt) {
            auto combinedRead = edit.Value().ReadCombinedHeights(brushLayer, rect, combined.View());
            auto layerRead = edit.Value().ReadHeights(brushLayer, rect, layer.View());
            if (!combinedRead || !layerRead) {
                return Fail("brush read", !combinedRead ? combinedRead.Error() : layerRead.Error());
            }

            SculptBrushValues(sign, combined.View(), layer.View());
        } else {
            auto read = edit.Value().ReadWeights(brushLayer, paintLayer, rect, weights.View());
            if (!read) {
                return Fail("brush read", read.Error());
            }

            PaintBrushValues(sign, weights.View());
        }

        const uint64 readDone = Now();
        auto written =
            kind == BrushKind::Sculpt
                ? edit.Value().WriteHeights(brushLayer, rect, layer.View())
                : edit.Value().WriteWeights(brushLayer, paintLayer, rect, weights.View());
        if (!written) {
            return Fail("brush write", written.Error());
        }

        const uint64 writeDone = Now();
        if (auto merged =
                MergeRegion(terrain, 0, 0, BrushComponentsPerSide, scope, scratch, segments);
            !merged) {
            return Fail("brush merge", merged.Error());
        }

        const uint64 done = Now();
        if (!reads.TryPushBack(readDone - start) || !writes.TryPushBack(writeDone - readDone) ||
            !totals.TryPushBack(done - start)) {
            return Fail("brush samples", ErrorCode::OutOfMemory);
        }
    }

    const double total = MedianMilliseconds(totals);
    printf("brush %s: %dx%d components (CSQ %d), %d edit layers, %d paint layers, %dx%d "
           "vertices, %u rounds\n",
           kind == BrushKind::Sculpt ? "sculpt" : "paint", BrushComponentsPerSide,
           BrushComponentsPerSide, ComponentQuads, EditLayerCount, PaintLayerCount, BrushSide,
           BrushSide, rounds);
    if (kind == BrushKind::Sculpt) {
        printf("  median ms: read+edit=%.3f write=%.3f heights=%.3f normals=%.3f total=%.3f "
               "(budget %.1f%s)\n",
               MedianMilliseconds(reads), MedianMilliseconds(writes),
               MedianMilliseconds(segments.heights), MedianMilliseconds(segments.normals), total,
               BrushBudgetMs, total <= BrushBudgetMs ? "" : ", over");
    } else {
        printf("  median ms: read+edit=%.3f write=%.3f weights=%.3f total=%.3f (budget %.1f%s)\n",
               MedianMilliseconds(reads), MedianMilliseconds(writes),
               MedianMilliseconds(segments.weights), total, BrushBudgetMs,
               total <= BrushBudgetMs ? "" : ", over");
    }

    printf("  checksum=%08x\n", MergedChecksum(terrain));
    return BenchStatus::Ok;
}

BenchStatus MeasureMerge(uint32 rounds) noexcept {
    BenchTerrain terrain;
    if (auto built = BuildTerrain(MergeComponentsPerSide, terrain); !built) {
        return Fail("merge terrain", built.Error());
    }

    MergeScratch scratch;
    MergeSegments segments;
    Array<uint64> totals{TerrainAllocator()};
    for (uint32 round = 0; round < rounds; ++round) {
        const uint64 start = Now();
        if (auto merged = MergeRegion(terrain, 0, 0, MergeComponentsPerSide, MergeScope::All,
                                      scratch, segments);
            !merged) {
            return Fail("merge", merged.Error());
        }

        if (!totals.TryPushBack(Now() - start)) {
            return Fail("merge samples", ErrorCode::OutOfMemory);
        }
    }

    const double total = MedianMilliseconds(totals);
    const int32 side = MergeComponentsPerSide * ComponentQuads + 1;
    printf("merge: %dx%d components (%dx%d vertices), %d edit layers, %d paint layers, %u rounds\n",
           MergeComponentsPerSide, MergeComponentsPerSide, side, side, EditLayerCount,
           PaintLayerCount, rounds);
    printf("  median ms: heights=%.3f normals=%.3f weights=%.3f total=%.3f (budget %.1f%s)\n",
           MedianMilliseconds(segments.heights), MedianMilliseconds(segments.normals),
           MedianMilliseconds(segments.weights), total, MergeBudgetMs,
           total <= MergeBudgetMs ? "" : ", over");
    printf("  checksum=%08x\n", MergedChecksum(terrain));
    return BenchStatus::Ok;
}

enum class LayoutCase : uint8 {
    AllThree,
    MixedOneThree,
    SparseOneThree
};

constexpr LayoutCase LayoutCases[] = {LayoutCase::AllThree, LayoutCase::MixedOneThree,
                                      LayoutCase::SparseOneThree};

const char* LayoutCaseName(LayoutCase layoutCase) noexcept {
    switch (layoutCase) {
    case LayoutCase::AllThree:
        return "all three layers";
    case LayoutCase::MixedOneThree:
        return "one/three checkerboard";
    case LayoutCase::SparseOneThree:
        return "sparse one/three";
    }

    return "unknown";
}

BenchStatus MeasureLayout(uint32 rounds) noexcept {
    auto texels = TerrainComponentTexels::Create(ComponentQuads, 1);
    if (!texels) {
        return Fail("layout texels", texels.Error());
    }

    Array<uint8> plane{TerrainAllocator()};
    if (!plane.TryResize(texels.Value().VertexCount())) {
        return Fail("layout plane", ErrorCode::OutOfMemory);
    }

    for (uint8& weight : plane) {
        weight = LayoutWeight;
    }

    const Span<const uint8> threePlanes[3] = {plane.View(), plane.View(), plane.View()};
    const Span<const uint8> onePlane[1] = {plane.View()};
    Array<TerrainWeightmapComponentLayers> inputs{TerrainAllocator()};
    const usize capacity = static_cast<usize>(LayoutComponentsPerSide) * LayoutComponentsPerSide;
    if (!inputs.TryReserve(capacity)) {
        return Fail("layout inputs", ErrorCode::OutOfMemory);
    }

    printf("layout: %dx%d component batch (CSQ %d), %u rounds\n", LayoutComponentsPerSide,
           LayoutComponentsPerSide, ComponentQuads, rounds);
    for (const LayoutCase layoutCase : LayoutCases) {
        inputs.Clear();
        for (int32 cy = 0; cy < LayoutComponentsPerSide; ++cy) {
            for (int32 cx = 0; cx < LayoutComponentsPerSide; ++cx) {
                bool three = true;
                if (layoutCase == LayoutCase::MixedOneThree) {
                    three = (cx + cy) % 2 == 0;
                } else if (layoutCase == LayoutCase::SparseOneThree) {
                    if (cx % SparseStride != 0 || cy % SparseStride != 0) {
                        continue;
                    }

                    three = (cx / SparseStride + cy / SparseStride) % 2 == 0;
                }

                TerrainWeightmapComponentLayers input;
                input.coordinate = IntVec2(cx, cy);
                input.layers = three ? Span<const Span<const uint8>>(threePlanes)
                                     : Span<const Span<const uint8>>(onePlane);
                if (!inputs.TryPushBack(input)) {
                    return Fail("layout inputs", ErrorCode::OutOfMemory);
                }
            }
        }

        Array<uint64> samples{TerrainAllocator()};
        usize textures = 0;
        for (uint32 round = 0; round < rounds; ++round) {
            const uint64 start = Now();
            auto layout = TerrainWeightmapLayout::Create(texels.Value(), inputs.View());
            const uint64 elapsed = Now() - start;
            if (!layout) {
                return Fail("layout", layout.Error());
            }

            textures = layout.Value().Textures().Size();
            if (!samples.TryPushBack(elapsed)) {
                return Fail("layout samples", ErrorCode::OutOfMemory);
            }
        }

        printf("  %s: components=%llu textures=%llu median=%.3f ms\n", LayoutCaseName(layoutCase),
               static_cast<unsigned long long>(inputs.Size()),
               static_cast<unsigned long long>(textures), MedianMilliseconds(samples));
    }

    return BenchStatus::Ok;
}

// 측정 입력용 64 bit LCG다(같은 seed면 늘 같은 ray). 곱수·증분은 Knuth MMIX 값이고, 위 53 bit를
// [0, 1) double로 옮긴다.
constexpr uint64 BenchRandomSeed = 0x9E3779B97F4A7C15ull;
constexpr uint64 BenchRandomMultiplier = 6364136223846793005ull;
constexpr uint64 BenchRandomIncrement = 1442695040888963407ull;
constexpr uint32 BenchRandomDiscardBits = 11;
constexpr double BenchRandomUnitScale = 1.0 / 9007199254740992.0; // 2⁻⁵³

struct BenchRandom {
    uint64 state = BenchRandomSeed;

    double NextUnit() noexcept {
        state = state * BenchRandomMultiplier + BenchRandomIncrement;
        return static_cast<double>(state >> BenchRandomDiscardBits) * BenchRandomUnitScale;
    }
};

BenchStatus MeasureRayCast(uint32 rounds, uint32 raysPerRound) noexcept {
    BenchTerrain terrain;
    if (auto built = BuildTerrain(MergeComponentsPerSide, terrain); !built) {
        return Fail("ray terrain", built.Error());
    }

    Array<TerrainHeightQueryComponent> components{TerrainAllocator()};
    float top = TerrainHeightCodec::ToLocalHeight(0);
    for (TerrainComponentEditData& data : terrain.components) {
        if (auto merged = MergeComponentHeights(terrain, data); !merged) {
            return Fail("ray merge", merged.Error());
        }

        for (const uint16 height : data.merged.heights) {
            top = math::Max(top, TerrainHeightCodec::ToLocalHeight(height));
        }
    }

    for (const TerrainEditComponent& edit : terrain.editComponents) {
        TerrainHeightQueryComponent component;
        component.sectionBase = edit.sectionBase;
        component.heights = edit.data->merged.heights.View();
        if (!components.TryPushBack(component)) {
            return Fail("ray components", ErrorCode::OutOfMemory);
        }
    }

    auto query = TerrainHeightQuery::Create(ComponentQuads, components.View());
    if (!query) {
        return Fail("ray query", query.Error());
    }

    const double extent = static_cast<double>(MergeComponentsPerSide * ComponentQuads);
    const Vec3d scale(ActorScale, ActorScale, ActorScale);
    const double infinity = platform::PlatformMath::Infinity<double>();
    Array<Vec3d> origins{TerrainAllocator()};
    Array<Vec3d> directions{TerrainAllocator()};
    if (!origins.TryResize(raysPerRound) || !directions.TryResize(raysPerRound)) {
        return Fail("ray inputs", ErrorCode::OutOfMemory);
    }

    printf("ray: %dx%d components, %u rounds x %u rays\n", MergeComponentsPerSide,
           MergeComponentsPerSide, rounds, raysPerRound);
    const double downwards[] = {ObliqueDownward, GrazingDownward};
    const char* const names[] = {"oblique 45 degrees", "grazing 2%"};
    BenchRandom random;
    for (usize kind = 0; kind < 2; ++kind) {
        Array<uint64> samples{TerrainAllocator()};
        usize hits = 0;
        for (uint32 round = 0; round < rounds; ++round) {
            for (uint32 index = 0; index < raysPerRound; ++index) {
                const double angle = random.NextUnit() * math::TwoPi<double>;
                const double x = random.NextUnit() * extent;
                const double y = random.NextUnit() * extent;
                double z = static_cast<double>(top) + ObliqueStartLift;
                if (kind != 0) {
                    const Optional<double> surface = query.Value().SampleHeightAt(x, y);
                    if (!surface.HasValue()) {
                        return Fail("ray start height", ErrorCode::InvalidArgument);
                    }

                    z = surface.Value() + GrazingStartLift;
                }

                origins[index] = Vec3d(x, y, z);
                directions[index] = Vec3d(math::Cos(angle), math::Sin(angle), -downwards[kind]);
            }

            const uint64 start = Now();
            for (uint32 index = 0; index < raysPerRound; ++index) {
                const auto hit =
                    query.Value().RayCast(origins[index], directions[index], infinity, scale);
                hits += hit.HasValue() ? 1 : 0;
            }

            if (!samples.TryPushBack(Now() - start)) {
                return Fail("ray samples", ErrorCode::OutOfMemory);
            }
        }

        const double perRayMicroseconds = MedianMilliseconds(samples) * MicrosecondsPerMillisecond /
                                          static_cast<double>(raysPerRound);
        printf("  %s: median=%.3f us/ray hits=%.1f%%\n", names[kind], perRayMicroseconds,
               Percent * static_cast<double>(hits) / (static_cast<double>(rounds) * raysPerRound));
    }

    return BenchStatus::Ok;
}

bool ParseCount(StringView text, uint32& value) noexcept {
    if (text.IsEmpty()) {
        return false;
    }

    uint64 parsed = 0;
    for (const char digit : text) {
        if (digit < '0' || digit > '9') {
            return false;
        }

        parsed = parsed * 10 + static_cast<uint64>(digit - '0');
        if (parsed > MaxRounds) {
            return false;
        }
    }

    value = static_cast<uint32>(parsed);
    return true;
}

int RunMain(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    uint32 brushRounds = DefaultBrushRounds;
    uint32 mergeRounds = DefaultMergeRounds;
    uint32 layoutRounds = DefaultLayoutRounds;
    uint32 rayRounds = DefaultRayRounds;
    uint32 raysPerRound = DefaultRaysPerRound;
    CookedBenchOptions cooked;
    cooked.rounds = DefaultCookedRounds;
    StringView weightPaths[MaxCookedWeightFiles];
    usize weightPathCount = 0;
    for (usize index = 0; index < arguments.Size(); index += 2) {
        const bool hasValue = index + 1 < arguments.Size();
        if (hasValue && arguments[index] == StringView("--cooked-heights")) {
            cooked.heightsPath = arguments[index + 1];
            continue;
        }

        if (hasValue && arguments[index] == StringView("--cooked-weights") &&
            weightPathCount < MaxCookedWeightFiles) {
            weightPaths[weightPathCount++] = arguments[index + 1];
            continue;
        }

        uint32* target = nullptr;
        if (arguments[index] == StringView("--brush")) {
            target = &brushRounds;
        } else if (arguments[index] == StringView("--merge")) {
            target = &mergeRounds;
        } else if (arguments[index] == StringView("--layout")) {
            target = &layoutRounds;
        } else if (arguments[index] == StringView("--ray-rounds")) {
            target = &rayRounds;
        } else if (arguments[index] == StringView("--rays")) {
            target = &raysPerRound;
        } else if (arguments[index] == StringView("--cooked")) {
            target = &cooked.rounds;
        } else {
            printf("TerrainBench: unknown argument\n");
            return static_cast<int>(BenchStatus::Usage);
        }

        if (!hasValue || !ParseCount(arguments[index + 1], *target)) {
            printf("TerrainBench: option needs a decimal count up to %u\n", MaxRounds);
            return static_cast<int>(BenchStatus::Usage);
        }
    }

    if (weightPathCount != 0 && cooked.heightsPath.IsEmpty()) {
        printf("TerrainBench: --cooked-weights needs --cooked-heights\n");
        return static_cast<int>(BenchStatus::Usage);
    }

    cooked.weightPaths = Span<const StringView>(weightPaths, weightPathCount);
    BenchStatus status = BenchStatus::Ok;
    if (brushRounds != 0) {
        status = MeasureBrush(brushRounds, BrushKind::Sculpt);
        if (status == BenchStatus::Ok) {
            status = MeasureBrush(brushRounds, BrushKind::Paint);
        }
    }

    if (status == BenchStatus::Ok && mergeRounds != 0) {
        status = MeasureMerge(mergeRounds);
    }

    if (status == BenchStatus::Ok && layoutRounds != 0) {
        status = MeasureLayout(layoutRounds);
    }

    if (status == BenchStatus::Ok && rayRounds != 0 && raysPerRound != 0) {
        status = MeasureRayCast(rayRounds, raysPerRound);
    }

    if (status == BenchStatus::Ok && cooked.rounds != 0 && !RunCookedBench(cooked)) {
        status = BenchStatus::Failed;
    }

    if (status != BenchStatus::Ok) {
        printf("TerrainBench failed with status %d\n", static_cast<int>(status));
    }

    return static_cast<int>(status);
}

} // namespace

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "TerrainBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace rocks::terrain_bench

ROCKS_IMPLEMENT_APPLICATION(rocks::terrain_bench::Describe)
