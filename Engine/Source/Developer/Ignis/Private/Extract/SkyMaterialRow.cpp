#include "SkyMaterialRow.h"

#include "ExtractState.h"
#include "SkyMaterials.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks::bake_extract {

SkyMaterialRow::SkyMaterialRow(const SkyMaterials& materials) noexcept
    : materials_(materials), emissions_(materials.state_.allocator),
      order_(materials.state_.allocator) {
}

uint32 SkyMaterialRow::MaterialOf(const SkyMaterialPoint& point) const noexcept {
    return materials_.state_.materials[point.backdrop.materialCombo].skyMaterial;
}

Result<void> SkyMaterialRow::PrepareProgram(uint32 material) noexcept {
    Allocator& allocator = materials_.state_.allocator;
    if (emissions_.IsEmpty()) {
        if (auto sized = emissions_.TryResize(materials_.programs_.Size()); !sized) {
            return sized;
        }
    }

    if (emissions_[material]) {
        return Result<void>::Success();
    }

    auto made = UniquePtr<bake_material::BakeSkyEmission>::TryMake(allocator, allocator,
                                                                   materials_.programs_[material]);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto prepared = made.Value()->Prepare(); !prepared) {
        failure_ = SkyMaterialFailure{material, made.Value()->FailedValue()};
        return prepared;
    }

    emissions_[material] = Move(made.Value());
    return Result<void>::Success();
}

Result<void> SkyMaterialRow::Evaluate(Span<const SkyMaterialPoint> points,
                                      Span<Vec3d> luminance) noexcept {
    order_.Clear();
    for (uint32 index = 0; index < points.Size(); ++index) {
        if (!points[index].backdrop.IsHit()) {
            continue;
        }

        if (auto pushed = order_.TryPushBack(index); !pushed) {
            return pushed;
        }
    }

    algo::Sort(order_.View(), [&](uint32 left, uint32 right) noexcept {
        const uint32 leftMaterial = MaterialOf(points[left]);
        const uint32 rightMaterial = MaterialOf(points[right]);
        if (leftMaterial != rightMaterial) {
            return leftMaterial < rightMaterial;
        }

        const uint32 leftInstance = points[left].backdrop.instance;
        const uint32 rightInstance = points[right].backdrop.instance;
        return leftInstance != rightInstance ? leftInstance < rightInstance : left < right;
    });

    for (usize first = 0; first < order_.Size();) {
        const SkyMaterialPoint& head = points[order_[first]];
        const uint32 material = MaterialOf(head);
        usize end = first + 1;
        while (end < order_.Size() && end - first < bake_material::BakeMaterialLanes &&
               points[order_[end]].backdrop.instance == head.backdrop.instance &&
               MaterialOf(points[order_[end]]) == material) {
            ++end;
        }

        if (auto prepared = PrepareProgram(material); !prepared) {
            return prepared;
        }

        const Span<const uint32> samples(order_.Data() + first, end - first);
        if (auto done = EvaluateBatch(material, samples, points, luminance); !done) {
            failure_ = SkyMaterialFailure{material, emissions_[material]->FailedValue()};
            return done;
        }

        first = end;
    }

    return Result<void>::Success();
}

Result<void> SkyMaterialRow::EvaluateBatch(uint32 material, Span<const uint32> samples,
                                           Span<const SkyMaterialPoint> points,
                                           Span<Vec3d> luminance) noexcept {
    bake_material::BakeSupplyPoint places[bake_material::BakeMaterialLanes];
    float weights[bake_material::BakeMaterialLanes * bake_material::BakeMaterialBarycentrics];
    Vec3d values[bake_material::BakeMaterialLanes];
    for (usize lane = 0; lane < samples.Size(); ++lane) {
        const SkyMaterialPoint& point = points[samples[lane]];
        places[lane].triangle = point.backdrop.triangle;
        places[lane].isFront = point.backdrop.isFront;
        places[lane].position = point.position;
        weights[lane * bake_material::BakeMaterialBarycentrics] = point.backdrop.weightB;
        weights[lane * bake_material::BakeMaterialBarycentrics + 1] = point.backdrop.weightC;
    }

    const uint32 number = points[samples[0]].backdrop.instance;
    const SkyMaterials::Instance& instance =
        materials_.instances_[materials_.instanceIndex_[number]];
    const bake_material::BakeSkyEmissionInput input{
        .mesh = &instance.mesh,
        .instance = &instance.values,
        .camera = materials_.camera_,
        .atmosphere = materials_.atmosphere_,
        .points = Span<const bake_material::BakeSupplyPoint>(places, samples.Size()),
        .barycentrics =
            Span<const float>(weights, samples.Size() * bake_material::BakeMaterialBarycentrics)};
    if (auto done = emissions_[material]->Evaluate(input, Span<Vec3d>(values, samples.Size()));
        !done) {
        return done;
    }

    for (usize lane = 0; lane < samples.Size(); ++lane) {
        luminance[samples[lane]] = values[lane];
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
