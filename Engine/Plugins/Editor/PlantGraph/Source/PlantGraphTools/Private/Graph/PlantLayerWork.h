#pragma once

#include "PlantNodeWorks.h"

#include <PlantGraphTools/Graph/PlantBodyLayer.h>
#include <PlantGraphTools/Graph/PlantDistributionLayer.h>
#include <PlantGraphTools/Graph/PlantGrowthLayer.h>

// 설정 노드의 값과 계산이다(Docs/Design/Foliage 16.7절). 묶음마다 ApplyPlantLayer가 있어야 한다.
namespace rocks::plant {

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

// Pin의 묶음을 받는 노드가 읽는 값이다.
template <PlantPinType Pin>
using PlantLayerOfPin =
    ConditionalT<IsPlantDistributionPin(Pin), PlantDistributionLayer,
                 ConditionalT<IsPlantBodySettingsPin(Pin), PlantBodyLayer, PlantGrowthLayer>>;

template <PlantPinType Pin>
using PlantLayerTarget =
    ConditionalT<IsPlantDistributionPin(Pin), PlantDistributionSettings, PlantGrowerSettings>;

template <class Settings, PlantPinType Pin>
class PlantSettingsLayer final : public PlantLayerOfPin<Pin> {
public:
    explicit PlantSettingsLayer(Allocator& allocator) noexcept
        : settings(MakePlantSettings<Settings>(allocator)) {
    }

    PlantPinType Type() const noexcept override {
        return Pin;
    }

    Result<void> ApplyTo(PlantLayerTarget<Pin>& to) const noexcept override {
        return ApplyPlantLayer(settings, to);
    }

    // 만들 때만 쓴다.
    Settings settings;
};

// Mesh Builder에 거는 묶음이다.
template <class Settings, PlantPinType Pin>
    requires(IsPlantBodySettingsPin(Pin))
class PlantSettingsLayer<Settings, Pin> final : public PlantBodyLayer {
public:
    explicit PlantSettingsLayer(Allocator& allocator) noexcept
        : settings(MakePlantSettings<Settings>(allocator)) {
    }

    PlantPinType Type() const noexcept override {
        return Pin;
    }

    Result<void> ApplyTo(PlantMeshBuilderSettings& to,
                         PlantBodyAssets& /*assets*/) const noexcept override {
        return ApplyPlantLayer(settings, to);
    }

    // 만들 때만 쓴다.
    Settings settings;
};

// 설정 노드의 계산이다. 읽은 설정을 값으로 낸다.
template <class Settings, PlantPinType Pin>
class PlantLayerWork final : public PlantNodeWork {
public:
    PlantLayerWork(SharedPtr<const PlantLayerOfPin<Pin>> layer, uint32 places) noexcept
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
    SharedPtr<const PlantLayerOfPin<Pin>> layer_;
    uint32 places_;
};

} // namespace rocks::plant
