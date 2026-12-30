#pragma once

// World의 지형에 칠하는 시험의 공용 틀이다(Docs/Design/Terrain 8.10.2절 — 에디터 데이터 빌드).
// TerrainPaintStrokeTests, TerrainPaintRestrictionTests, TerrainLayerAllowListTests가 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/World/TerrainPaintStroke.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_paint_world {

using namespace terrain_sculpt_world;

// 정점 사이가 100 cm라 반경이 네 정점이다.
inline constexpr float PaintRadius = 400.0f;

inline TerrainPaintValues PaintValues(float strength) noexcept {
    TerrainPaintValues values;
    values.strength = strength;
    values.brushRadius = PaintRadius;
    values.brushFalloff = 0.5f;
    return values;
}

// 풀과 바위가 목록에 있는 지형이다.
struct PaintScene : SculptScene {
    PaintScene(int32 countX, int32 countY) noexcept : SculptScene(countX, countY, false, true) {
        whole = IntRect(IntVec2(0, 0), IntVec2(countX * PartsQuads + 1, countY * PartsQuads + 1));
    }

    // layer의 rect(끝 정점을 넣는다)를 layerInfo의 weight 하나로 채우고 병합한다.
    bool Fill(const Guid& layer, const AssetId& layerInfo, const TerrainVertexRect& rect,
              uint8 weight) noexcept {
        Array<uint8> weights(TerrainAllocator());
        const usize count = static_cast<usize>(rect.max.x - rect.min.x + 1) *
                            static_cast<usize>(rect.max.y - rect.min.y + 1);
        if (!weights.TryResize(count)) {
            return false;
        }

        for (uint8& value : weights) {
            value = weight;
        }

        {
            TerrainDiscardChangeSink discard;
            auto edit = TerrainWorldEdit::Open(GetWorld(), guid, discard);
            if (!edit ||
                !edit.Value().Data().WriteWeights(layer, layerInfo, rect, weights.View())) {
                return false;
            }
        }

        return Subsystem().RequestFullMerge(guid, TerrainMergeKind::Weightmap).IsOk() &&
               MergeWeights();
    }

    TerrainVertexRect Whole() const noexcept {
        return {whole.min, IntVec2(whole.max.x - 1, whole.max.y - 1)};
    }

    TerrainVertexRect Cell(IntVec2 key) const noexcept {
        const IntVec2 low(key.x * PartsQuads, key.y * PartsQuads);
        return {low, IntVec2(low.x + PartsQuads, low.y + PartsQuads)};
    }

    // 칸 key의 component가 base layer에 가진 평면의 값이다. 평면이 없으면 −1이다.
    int32 PlaneAt(IntVec2 key, const AssetId& layerInfo, IntVec2 local) noexcept {
        const ObjectHandle component = PartsComponent(GetWorld(), guid, key);
        auto value =
            GetWorld().With<TerrainComponent>(component, [&](TerrainComponent& read) noexcept {
                const TerrainEditLayerData* layer = read.EditData()->FindLayer(base);
                const TerrainEditLayerWeights* plane =
                    layer != nullptr ? layer->FindWeights(layerInfo) : nullptr;
                return plane != nullptr
                           ? static_cast<int32>(
                                 plane->weights[static_cast<usize>(local.y) * (PartsQuads + 1) +
                                                static_cast<usize>(local.x)])
                           : -1;
            });
        CHECK(value);
        return value ? value.Value() : -1;
    }

    bool HasPlane(IntVec2 key, const AssetId& layerInfo) noexcept {
        return PlaneAt(key, layerInfo, IntVec2(0, 0)) >= 0;
    }

    usize AllowCount(IntVec2 key) noexcept {
        auto count = GetWorld().With<TerrainComponent>(
            PartsComponent(GetWorld(), guid, key),
            [](TerrainComponent& component) noexcept { return component.layerAllowList.Size(); });
        CHECK(count);
        return count ? count.Value() : 0;
    }

    // position에 칠한다.
    Result<IntRect> Paint(TerrainPaintStroke& stroke, const TerrainPaintValues& paint,
                          Vec2d position, bool isInverted, bool isExclusive,
                          TerrainChangeSink& sink) noexcept {
        const TerrainBrushPosition positions[] = {{position, isInverted}};
        return stroke.Apply(GetWorld(), shared, paint, TerrainStrokeBrush{}, positions, isExclusive,
                            sink);
    }

    TerrainSculptValues shared;
    // 지형의 정점이다(max는 들지 않는다).
    IntRect whole;
};

} // namespace rocks::test::terrain_paint_world

#endif // ROCKS_WITH_EDITOR_DATA
