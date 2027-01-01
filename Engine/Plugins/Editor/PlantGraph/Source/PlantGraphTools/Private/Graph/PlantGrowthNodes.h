#pragma once

#include "PlantNodeWorks.h"

#include <PlantGraph/Nodes/PlantAuxinNodeSettings.h>
#include <PlantGraph/Nodes/PlantBifurcationNodeSettings.h>
#include <PlantGraph/Nodes/PlantDirectionalNodeSettings.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.h>
#include <PlantGraph/Nodes/PlantPhototropismNodeSettings.h>
#include <PlantGraph/Nodes/PlantPhyllotaxyNodeSettings.h>
#include <PlantGraphTools/Graph/PlantGrowthLayer.h>

// Grower와 그 설정 노드의 계산이다(Docs/Design/Foliage 16.7, 16.8절). 노드 종류
// 표(PlantNodeType.cpp)가 읽는다.
namespace rocks::plant {

// Grower의 계산이다. 입력은 뼈대와 설정 묶음들이다. 빛을 가리는 메시는 계획을 만들 때 얻어 둔다.
class PlantGrowerWork final : public PlantNodeWork {
public:
    explicit PlantGrowerWork(Allocator& allocator) noexcept
        : settings_(allocator), obstacles_(allocator) {
    }

    // 오류: 설정을 읽는 오류, 메시를 얻는 오류(source.problem에 까닭을 적는다).
    Result<void> Load(const PlantSettingsSource& source) noexcept;

    Result<PlantValue> Run(PlantNodeCall& call) const noexcept override;

    ContentHash OutsideHash() const noexcept override {
        return outsideHash_;
    }

private:
    struct Obstacle {
        SharedPtr<const PlantSourceMesh> mesh;
        Transform3d placement;
    };

    // mesh를 얻고 triangles에 삼각형의 수를 더한다.
    static Result<void> Take(const PlantSettingsSource& source,
                             const SoftObjectRef<StaticMesh>& mesh,
                             SharedPtr<const PlantSourceMesh>& out, usize& triangles) noexcept;

    PlantGrowerNodeSettings settings_;
    SharedPtr<const PlantSourceMesh> leafMesh_;
    Array<Obstacle> obstacles_;
    ContentHash outsideHash_;
};

// 설정 노드의 값을 Grower의 설정에 덮는다(PlantGrowthLayer::ApplyTo).
Result<void> ApplyPlantLayer(const PlantGrowthSettings& from, PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantPhyllotaxyNodeSettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantBifurcationNodeSettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantAuxinNodeSettings& from, PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantPhototropismNodeSettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantDirectionalNodeSettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantGrowthGravitySettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantFoliageSettings& from, PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantAgeSenescenceSettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantLightSenescenceSettings& from,
                             PlantGrowerSettings& to) noexcept;

// 값을 거는 곳들의 비트다. 거는 곳이 없는 묶음은 0이다.
template <class Settings>
uint32 PlantLayerPlaces(const Settings& settings) noexcept {
    uint32 places = 0;
    if constexpr (requires { settings.isOnTrunk; }) {
        places |= (settings.isOnTrunk ? 1u : 0u) | (settings.isOnBranches ? 2u : 0u);
    }

    if constexpr (requires { settings.isOnLeaves; }) {
        places |= settings.isOnLeaves ? 4u : 0u;
    }

    return places;
}

template <class Settings, PlantPinType Pin>
class PlantSettingsLayer final : public PlantGrowthLayer {
public:
    explicit PlantSettingsLayer(Allocator& allocator) noexcept
        : settings(MakePlantSettings<Settings>(allocator)) {
    }

    PlantPinType Type() const noexcept override {
        return Pin;
    }

    Result<void> ApplyTo(PlantGrowerSettings& to) const noexcept override {
        return ApplyPlantLayer(settings, to);
    }

    // 만들 때만 쓴다.
    Settings settings;
};

// 설정 노드의 계산이다. 읽은 설정을 값으로 낸다.
template <class Settings, PlantPinType Pin>
class PlantLayerWork final : public PlantNodeWork {
public:
    PlantLayerWork(SharedPtr<const PlantGrowthLayer> layer, uint32 places) noexcept
        : layer_(Move(layer)), places_(places) {
    }

    static Result<UniquePtr<PlantNodeWork>> Make(const PlantSettingsSource& source) noexcept {
        using Made = Result<UniquePtr<PlantNodeWork>>;
        auto layer = SharedPtr<PlantSettingsLayer<Settings, Pin>>::TryMake(source.allocator,
                                                                           source.allocator);
        if (!layer) {
            return Made::Failure(layer.Error());
        }

        if (auto loaded = LoadPlantSettings(source, layer.Value()->settings); !loaded) {
            return Made::Failure(loaded.Error());
        }

        const uint32 places = PlantLayerPlaces(layer.Value()->settings);
        auto work =
            UniquePtr<PlantLayerWork>::TryMake(source.allocator, Move(layer.Value()), places);
        return work ? Made::Success(UniquePtr<PlantNodeWork>(Move(work.Value())))
                    : Made::Failure(work.Error());
    }

    Result<PlantValue> Run(PlantNodeCall& /*call*/) const noexcept override {
        return Result<PlantValue>::Success(PlantValue::FromLayer(layer_));
    }

    uint32 Places() const noexcept override {
        return places_;
    }

private:
    SharedPtr<const PlantGrowthLayer> layer_;
    uint32 places_;
};

} // namespace rocks::plant
