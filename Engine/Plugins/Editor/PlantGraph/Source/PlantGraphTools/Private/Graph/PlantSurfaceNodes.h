#pragma once

#include "PlantNodeWorks.h"

#include <PlantGraph/Body/PlantDisplacementSettings.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.h>
#include <PlantGraph/Nodes/PlantProfileNodeSettings.h>
#include <PlantGraphTools/Graph/PlantBodyLayer.h>

// 단면과 변위를 거는 노드의 계산이다(Docs/Design/Foliage 20장). 노드 종류 표(PlantNodeType.cpp)가
// 읽는다.
namespace rocks::plant {

// settings의 그림을 heights에 얻는다. 읽을 그림이 없으면 비운다. 오류: 읽을 수 없는 그림의 오류.
// source.problem에 까닭을 적는다.
Result<void> TakePlantHeights(const PlantSettingsSource& source,
                              const PlantDisplacementSettings& settings,
                              SharedPtr<const PlantHeightMap>& heights) noexcept;

// heights가 sRGB 그림이면 경고한다. heights는 null이어도 된다. 오류: 할당 실패.
Result<void> WarnOfSrgbHeights(const PlantHeightMap* heights, PlantNodeCall& call) noexcept;

// Plant Profile 노드다.
class PlantProfileWork final : public PlantNodeWork {
public:
    explicit PlantProfileWork(Allocator& /*allocator*/) noexcept {
    }

    Result<void> Load(const PlantSettingsSource& source) noexcept;
    Result<PlantValue> Run(PlantNodeCall& call) const noexcept override;

    ContentHash OutsideHash() const noexcept override {
        return shape_->Hash();
    }

private:
    SharedPtr<const PlantProfileShape> shape_;
};

// Bark Sheet 노드다.
class PlantBarkSheetWork final : public PlantNodeWork {
public:
    explicit PlantBarkSheetWork(Allocator& allocator) noexcept
        : allocator_(allocator), warnings_(allocator) {
    }

    Result<void> Load(const PlantSettingsSource& source) noexcept;
    Result<PlantValue> Run(PlantNodeCall& call) const noexcept override;

    ContentHash OutsideHash() const noexcept override {
        return hash_;
    }

private:
    Result<void> ReadStrip(const PlantSettingsSource& source, const PlantBarkStrip& strip,
                           uint32 number, PlantBarkSlice& slice, PlantImageSize& size) noexcept;

    Allocator& allocator_;
    SharedPtr<const PlantBarkSheet> sheet_;
    Array<PlantGraphProblem> warnings_;
    ContentHash hash_{};
};

// Displacement 노드다.
class PlantDisplacementWork final : public PlantNodeWork {
public:
    explicit PlantDisplacementWork(Allocator& allocator) noexcept : settings_(allocator) {
    }

    Result<void> Load(const PlantSettingsSource& source) noexcept;
    Result<PlantValue> Run(PlantNodeCall& call) const noexcept override;

    ContentHash OutsideHash() const noexcept override {
        return heights_ ? heights_->Hash() : ContentHash{};
    }

private:
    PlantDisplacementSettings settings_;
    SharedPtr<const PlantHeightMap> heights_;
};

} // namespace rocks::plant
