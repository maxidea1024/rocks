// 가지에 놓는 시험이 함께 쓰는 것이다(Docs/Design/Foliage 17.16절).
#pragma once

#include "PlantBodyTestSupport.h"

#include <Core/Move.h>
#include <PlantGraphTools/Distribution/PlantSiteFinding.h>

namespace rocks::test::plant_site {

using namespace rocks::plant;
using namespace plant_skeleton;

inline bool IsNearTo(float left, float right, float slack = 0.01f) noexcept {
    return math::Abs(left - right) <= slack;
}

inline bool IsNearTo(const Vec3& left, const Vec3& right, float slack = 0.001f) noexcept {
    return Distance(left, right) <= slack;
}

// 놓을 나무다. 뼈대를 채운 뒤 Finish를 부른다.
struct SitePlant {
    SitePlant() noexcept
        : skeleton(TestAllocator()), tree(TestAllocator()), baseRadii(TestAllocator()) {
    }

    // 가지의 첫 굵기는 첫 점의 것이다.
    void Finish() noexcept {
        PlantSkeletonFault fault = PlantSkeletonFault::None;
        CHECK(tree.Build(skeleton, fault));
        baseRadii.Clear();
        for (const PlantBranch& branch : skeleton.branches) {
            CHECK(
                baseRadii.TryPushBack(float{skeleton.points[skeleton.PointsOf(branch)[0]].radius}));
        }
    }

    PlantSiteSource Source() const noexcept {
        return {skeleton, tree, baseRadii.View()};
    }

    Array<PlantSite> Find(const PlantDistributionSettings& settings,
                          float trunkOffset = 0.0f) const noexcept {
        Array<PlantSite> sites(TestAllocator());
        CHECK(FindPlantSites(settings, Source(), trunkOffset, 1000000, nullptr, sites));
        return sites;
    }

    PlantSkeleton skeleton;
    PlantSkeletonTree tree;
    Array<float> baseRadii;
};

// 높이 400cm인 곧은 줄기다. 에틸렌은 끝에서 0, 밑동에서 1이고 곁눈은 +X, 위쪽은 +Y다.
inline void BuildGrownPole(SitePlant& plant, uint32 count = 5) noexcept {
    Array<uint32> points(TestAllocator());
    for (uint32 at = 0; at < count; ++at) {
        const float height = 400.0f * static_cast<float>(at) / static_cast<float>(count - 1);
        CHECK(points.TryPushBack(AddPoint(plant.skeleton, Vec3(0.0f, 0.0f, height), 2.0f, height)));
    }

    AddBranch(plant.skeleton, 1, 0, 1, 1, points.View());
    plant_body::AddGrowth(plant.skeleton);
    for (usize at = 0; at < plant.skeleton.points.Size(); ++at) {
        PlantBudGrowth& growth = plant.skeleton.growth[at];
        growth.hormones.ethylene = 1.0f - plant.skeleton.points[at].position.z / 400.0f;
        growth.light.available = plant.skeleton.points[at].position.z / 400.0f;
        growth.directions.lightOptimal = Vec3(0.0f, 1.0f, 0.0f);
    }

    plant.Finish();
}

inline PlantDistributionSettings ParametricSites(int32 density,
                                                 PlantDistributionBasis basis) noexcept {
    PlantDistributionSettings settings(TestAllocator());
    settings.mode = PlantDistributionMode::Parametric;
    settings.parametric.density = density;
    settings.parametric.spacingBasis = basis;
    settings.parametric.axilAngle = 0.0f;
    settings.parametric.arrangement.type = PlantPhyllotaxyType::Alternate;
    return settings;
}

inline PlantDistributionSettings HormoneSites(float spacing, float threshold = 1.0f) noexcept {
    PlantDistributionSettings settings(TestAllocator());
    settings.hormone.spacing = spacing;
    settings.hormone.ethyleneThreshold = threshold;
    return settings;
}

// 곡선을 어디서나 value로 만든다.
inline void MakeFlat(TangentCurve& curve, float value) noexcept {
    CHECK(curve.TryUpdateOrAddKey(0.0f, value) && curve.TryUpdateOrAddKey(1.0f, value));
}

inline usize SitesOnBranch(const Array<PlantSite>& sites, uint32 branch) noexcept {
    usize count = 0;
    for (const PlantSite& site : sites) {
        count += site.branch == branch ? 1 : 0;
    }

    return count;
}

inline bool IsSameSite(const PlantSite& left, const PlantSite& right) noexcept {
    return left.position == right.position && left.aim == right.aim && left.face == right.face &&
           left.scale == right.scale && left.branch == right.branch &&
           left.segment == right.segment && left.fraction == right.fraction &&
           left.index == right.index;
}

} // namespace rocks::test::plant_site
