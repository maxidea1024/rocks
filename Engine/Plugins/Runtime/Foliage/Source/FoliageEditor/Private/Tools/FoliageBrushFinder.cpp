#include "FoliageBrushFinder.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorViewport/EditorViewportViewFill.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <FoliageTools/Stroke/FoliageStroke.h>
#include <FoliageTools/Surface/FoliageSurfaceFilter.h>
#include <FoliageTools/Surface/FoliageSurfaceQuery.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>
#include <FoliageTools/Surface/FoliageSurfaceVisitor.h>
#include <World/World.h>

namespace rocks {

namespace {

// 직교 화면의 광선은 보이는 깊이의 앞 끝에서 시작하므로 그 깊이를 다 지나야 한다.
constexpr double FoliageBrushRayLength = 2.0 * editor::EditorViewportOrthoDepthHalfRange;

// 획이 놓은 식생을 지나간다. 그러지 않으면 붓이 방금 놓은 나무를 타고 올라간다.
class SkipOwnFoliage final : public FoliageSurfaceVisitor {
public:
    SkipOwnFoliage(const FoliageWorldSubsystem& foliage, const FoliageStroke& stroke) noexcept
        : foliage_(foliage), stroke_(stroke) {
    }

    FoliageSurfaceVerdict Visit(const FoliageSurfaceHit& hit) noexcept override {
        if (hit.kind != FoliageSurfaceKind::Foliage) {
            return FoliageSurfaceVerdict::Accept;
        }

        const auto place = foliage_.FindInstance(hit.surface.component, hit.surface.item);
        const bool isOwn = place && stroke_.HasPlaced({place->cell, place->block, place->id});
        return isOwn ? FoliageSurfaceVerdict::Skip : FoliageSurfaceVerdict::Accept;
    }

private:
    const FoliageWorldSubsystem& foliage_;
    const FoliageStroke& stroke_;
};

} // namespace

Result<Optional<FoliageSurfaceHit>> FindFoliageBrush(World& world, const Ray<double>& ray,
                                                     const FoliageSurfaceFilter& filter,
                                                     const FoliageStroke* stroke) noexcept {
    FoliageSurfaceTracer tracer(world);
    FoliageSurfaceQuery query;
    query.segment = {ray.origin, ray.origin + ray.direction * FoliageBrushRayLength};
    query.filter = &filter;
    const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    if (stroke == nullptr || foliage == nullptr) {
        return tracer.Trace(query);
    }

    SkipOwnFoliage own(*foliage, *stroke);
    return tracer.Trace(query, &own);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
