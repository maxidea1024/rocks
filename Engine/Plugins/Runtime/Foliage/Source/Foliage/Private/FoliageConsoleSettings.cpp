// 식생 콘솔 변수와 품질 묶음(Docs/Design/Foliage 8.7절).
#include <Config/CVar.h>
#include <Config/CVarAccess.h>
#include <Config/CVarGroup.h>
#include <Config/ConfigContext.h>
#include <Core/Error.h>
#include <Foliage/FoliageConsoleSettings.h>
#include <Foliage/FoliageConsoleValues.h>

namespace rocks {

namespace foliage_console_detail {

constexpr int32 FoliageDefaultQuality = 3;
constexpr int32 FoliageMaxInstancesLimit = 1048576;

constinit cvar::CVar<float> DensityScaleVar =
    cvar::Var("foliage.density_scale", 1.0f)
        .Help("Fraction of the instances that is kept for foliage types that allow density "
              "scaling. Foliage with collision ignores it.")
        .Range(0.0f, 1.0f);

constinit cvar::CVar<float> CullDistanceScaleVar =
    cvar::Var("foliage.cull_distance_scale", 1.0f)
        .Help("Multiplier of the cull distances of foliage types that allow cull distance scaling.")
        .Range(0.0f, 1.0f);

constinit cvar::CVar<bool> DiscardOnLoadVar =
    cvar::Var("foliage.discard_on_load", false)
        .Help("Whether games leave out the foliage types that allow it, including their collision. "
              "Applies to foliage that loads after the change.");

constinit cvar::CVar<int32> MaxInstancesPerFrameVar =
    cvar::Var("foliage.max_instances_per_frame", 65536)
        .Help("Foliage instances without collision that are created in one frame.")
        .Range(1, FoliageMaxInstancesLimit);

constinit cvar::CVar<float> OffGroundThresholdVar =
    cvar::Var("foliage.off_ground_threshold", 5.0f)
        .Help("Distance (cm) from its base beyond which the foliage mode reports an instance as "
              "invalid.")
        .Range(0.1f, 10000.0f);

// UE sg.FoliageQuality의 0–3이다(BaseScalability.ini). UE는 이 묶음에서 grass의 밀도도 바꾸지만
// Rocks의 grass는 quality.terrain이 갖는다.
constinit cvar::CVarGroup FoliageQualityGroup =
    cvar::Group("quality.foliage", FoliageDefaultQuality)
        .Help("Foliage scalability")
        .Level(0, {{DensityScaleVar, 0.0f}})
        .Level(1, {{DensityScaleVar, 0.4f}})
        .Level(2, {{DensityScaleVar, 0.8f}})
        .Level(3, {{DensityScaleVar, 1.0f}});

} // namespace foliage_console_detail

namespace foliage {

Result<void> RegisterFoliageConsoleSettings(config::ConfigContext& context) noexcept {
    using namespace foliage_console_detail;
    if (auto region = context.RegisterConsoleRegion("foliage");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(DensityScaleVar, CullDistanceScaleVar, DiscardOnLoadVar,
                            MaxInstancesPerFrameVar, OffGroundThresholdVar, FoliageQualityGroup);
}

} // namespace foliage

FoliageConsoleValues FoliageConsoleValues::Current() noexcept {
    using namespace foliage_console_detail;
    FoliageConsoleValues values;
    values.densityScale = DensityScaleVar.Get();
    values.cullDistanceScale = CullDistanceScaleVar.Get();
    values.discardOnLoad = DiscardOnLoadVar.Get();
    values.maxInstancesPerFrame = MaxInstancesPerFrameVar.Get();
    values.offGroundThreshold = OffGroundThresholdVar.Get();
    return values;
}

} // namespace rocks
