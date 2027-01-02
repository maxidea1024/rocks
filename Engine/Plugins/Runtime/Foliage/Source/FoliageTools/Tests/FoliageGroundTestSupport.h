#pragma once

// 식생이 놓인 지형을 고치는 시험의 공용 틀이다(Docs/Design/Foliage 12.9절 FL4c).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageBaseTestSupport.h"
#include "FoliageTerrainTestSupport.h"

#include <FoliageTools/Edit/FoliageTerrainSnap.h>
#include <FoliageTools/Placement/FoliagePaintTypeSource.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainHeightsArea.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

namespace rocks::test::foliage_ground {

using namespace rocks::test::foliage_base;
using namespace rocks::test::foliage_terrain;

// 병합 높이로 1 m다. 지형의 배율이 100이라 로컬 1 cm다.
inline constexpr int32 HeightPerMeter = 128;

// 칸 둘인 평평한 지형에 풀을 칠한 World다. 둘의 경계는 x = 700 cm이고 풀은 그 둘레에 있다.
struct GroundBench {
    explicit GroundBench(SurfaceBench::EditGrass edit = &FillGrass,
                         const Quatd& turn = Quatd::Identity()) noexcept
        : bench(edit) {
        terrain = SpawnEmptyTerrain(Current(), TerrainId, turn);
        REQUIRE(!terrain.IsNull());
        for (int32 column = 0; column < 2; ++column) {
            cells[column] = AddTerrainCell(Current(), terrain, column, true);
            REQUIRE(!cells[column].IsNull());
        }

        REQUIRE(bench.surface.rig.Tick() && PaintAcross(turn) == BrushCount);
        REQUIRE(bench.surface.rig.Settle());
        keys = AllKeys(bench);
        before = bench.CopyAll();
        feet = FeetOf(Current(), keys);
    }

    // 두 칸의 경계에 지형의 면을 따라 한 번 칠한다.
    usize PaintAcross(const Quatd& turn) noexcept {
        FoliageBrush brush = StrokeBench::BrushAt(700.0, 350.0);
        brush.center = turn.RotateVector(brush.center);
        brush.normal = turn.RotateVector(brush.normal);
        FoliageStroke stroke = bench.Begin();
        auto painted = stroke.Paint(*bench.grass, brush);
        CHECK(painted && stroke.Finish());
        return painted ? painted.Value().added : 0;
    }

    World& Current() noexcept {
        return bench.Current();
    }

    TerrainWorldSubsystem& Terrains() noexcept {
        return *Current().GetSubsystem<TerrainWorldSubsystem>();
    }

    // area의 정점을 shape(x, y)의 병합 높이로 바꾸고 알린다. 충돌은 그대로다.
    template <class Shape>
    void Sculpt(const TerrainHeightsArea& area, Shape&& shape) noexcept {
        EditCells(TerrainMergeKind::Heightmap, [&](TerrainComponentEditData& data, int32 column) {
            for (int32 y = 0; y <= TerrainQuads; ++y) {
                for (int32 x = 0; x <= TerrainQuads; ++x) {
                    const int32 at = column * TerrainQuads + x;
                    if (at >= area.min.x && at <= area.max.x && y >= area.min.y &&
                        y <= area.max.y) {
                        data.merged.heights[TerrainVertex(x, y)] =
                            static_cast<uint16>(HeightfieldZeroHeight + shape(at, y));
                    }
                }
            }
        });
    }

    // 정점 (x, y)에서 시작하는 quad들을 구멍으로 만든다.
    void Dig(const TerrainHeightsArea& quads) noexcept {
        EditCells(TerrainMergeKind::Weightmap, [&](TerrainComponentEditData& data, int32 column) {
            TerrainMergedWeights holes;
            holes.layerInfo = EngineTerrainHoleLayerId;
            CHECK(holes.weights.TryResize(TerrainVertex(0, TerrainQuads + 1)));
            for (int32 y = 0; y <= TerrainQuads; ++y) {
                for (int32 x = 0; x <= TerrainQuads; ++x) {
                    const int32 at = column * TerrainQuads + x;
                    const bool isHole = at >= quads.min.x && at <= quads.max.x &&
                                        y >= quads.min.y && y <= quads.max.y;
                    holes.weights[TerrainVertex(x, y)] = isHole ? uint8{255} : uint8{0};
                }
            }

            CHECK(data.merged.weights.TryPushBack(Move(holes)));
        });
    }

    // key의 식생이 땅에 닿아 있고, 지형 공간의 x와 y는 foot에서 그대로인지다.
    bool IsOnGround(const FoliageInstanceKey& key, const Vec3d& foot) noexcept {
        const Optional<Transform> place = Terrains().TerrainToWorld(TerrainId);
        if (!place) {
            return false;
        }

        auto was = place->TryInverseTransformPoint(foot);
        auto now = place->TryInverseTransformPoint(FootOf(Current(), key));
        if (!was || !now) {
            return false;
        }

        const Optional<double> height =
            Terrains().SampleHeightAt(TerrainId, now.Value().x, now.Value().y);
        // 지형 공간의 1은 월드의 1 m다.
        return height && IsNear(now.Value().z * TerrainScale, *height * TerrainScale) &&
               IsNear(now.Value().x * TerrainScale, was.Value().x * TerrainScale) &&
               IsNear(now.Value().y * TerrainScale, was.Value().y * TerrainScale);
    }

    // 처음의 모든 식생이 땅에 있는지다.
    bool AreAllOnGround() noexcept {
        for (usize index = 0; index < keys.Size(); ++index) {
            if (!IsOnGround(keys[index], feet[index])) {
                return false;
            }
        }

        return true;
    }

    // 지형의 컴포넌트를 적은 모든 줄이다.
    Array<FoliageRowKey> Rows() noexcept {
        Array<FoliageRowKey> rows(FoliageAllocator());
        for (const ObjectHandle cell : cells) {
            const Array<FoliageRowKey> each = RowsOf(Current(), cell);
            CHECK(rows.TryAppend(each.View()));
        }

        return rows;
    }

    // 컴포넌트를 지운다. 비운 자리의 핸들은 null이다.
    void DropCell(int32 column) noexcept {
        const TerrainInfo* const info = Terrains().FindInfo(TerrainId);
        REQUIRE(info != nullptr);
        const ObjectHandle shown = info->FindComponent(IntVec2{column, 0});
        REQUIRE(Current().DestroyComponent(shown) && Current().DestroyComponent(cells[column]));
        cells[column] = {};
        REQUIRE(bench.surface.rig.Tick());
    }

    StrokeBench bench;
    ObjectHandle terrain;
    ObjectHandle cells[2];
    Array<FoliageInstanceKey> keys{FoliageAllocator()};
    Array<FoliageInstance> before{FoliageAllocator()};
    Array<Vec3d> feet{FoliageAllocator()};

private:
    template <class Edit>
    void EditCells(TerrainMergeKind kind, Edit&& edit) noexcept {
        for (int32 column = 0; column < 2; ++column) {
            const ObjectHandle component =
                Terrains().FindInfo(TerrainId)->FindComponent(IntVec2{column, 0});
            if (component.IsNull()) {
                continue;
            }

            CHECK(
                Current().With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                    edit(*value.EditData(), column);
                    return Terrains().NotifyMergedDataChanged(TerrainId, component, kind);
                }));
        }
    }
};

// 종류 하나만 아는 곳이다. 물은 수를 센다.
class OneTypeSource final : public FoliagePaintTypeSource {
public:
    explicit OneTypeSource(const FoliagePaintType& type) noexcept : type_(type) {
    }

    const FoliagePaintType* Find(const SoftObjectRef<FoliageType>& type) noexcept override {
        ++asked;
        return type == type_.Type() ? &type_ : nullptr;
    }

    int32 asked = 0;

private:
    const FoliagePaintType& type_;
};

} // namespace rocks::test::foliage_ground
#endif
