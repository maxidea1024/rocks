#include "FullBodyRigSettings.h"

#include "RigPropertyFields.h"

#include <IkRig/FullBodyIkBone.generated.h>
#include <IkRig/FullBodyIkGoal.generated.h>
#include <IkRig/FullBodyIkLimit.generated.h>
#include <IkRig/FullBodyIkRootPrePull.generated.h>

namespace rocks::rig_nodes {

namespace {

// RigFullBodyIkProperties의 MaxElements와 같다. 손상된 파일의 수로 메모리를 얻지 않게 한다.
constexpr usize MaxGoals = 256;
constexpr usize MaxBones = 1024;

Result<void> ReadTuning(nodegraph::NodePropertyReader& properties, FullBodyIkTuning& out) noexcept {
    return RigPropertyFields(properties)
        .Int("iterations", out.iterations)
        .Int("subIterations", out.subIterations)
        .Float("massMultiplier", out.massMultiplier)
        .Bool("allowsStretch", out.allowsStretch)
        .Enum("rootBehavior", FullBodyIkRootBehavior::Free, out.rootBehavior)
        .Struct("rootPrePull", GeneratedType<FullBodyIkRootPrePull>::Schema(),
                [&pull = out.rootPrePull](RigPropertyFields& fields) noexcept {
                    fields.Float("positionAlpha", pull.positionAlpha)
                        .Vector("positionAxisAlpha", pull.positionAxisAlpha)
                        .Float("rotationAlpha", pull.rotationAlpha)
                        .Vector("rotationAxisAlpha", pull.rotationAxisAlpha);
                })
        .Float("pullChainAlpha", out.pullChainAlpha)
        .Float("maxAngle", out.maxAngle)
        .Float("overRelaxation", out.overRelaxation)
        .Finish();
}

Result<void> ReadEntry(RigSettingsReader& reader, FullBodyIkGoal& out) noexcept {
    auto name = reader.ReadName("goal");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out.goal = name.Value();
    return RigPropertyFields(reader.Properties())
        .Int("chainDepth", out.chainDepth)
        .Float("strengthAlpha", out.strengthAlpha)
        .Float("pullChainAlpha", out.pullChainAlpha)
        .Float("pinRotation", out.pinRotation)
        .Finish();
}

RigPropertyFields& ReadLimit(RigPropertyFields& fields, StringView field,
                             FullBodyIkLimit& out) noexcept {
    return fields.Struct(field, GeneratedType<FullBodyIkLimit>::Schema(),
                         [&out](RigPropertyFields& limit) noexcept {
                             limit.Enum("mode", FullBodyIkLimitMode::Locked, out.mode)
                                 .Float("minimum", out.minimum)
                                 .Float("maximum", out.maximum);
                         });
}

Result<void> ReadEntry(RigSettingsReader& reader, FullBodyIkBone& out) noexcept {
    auto name = reader.ReadName("bone");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out.bone = name.Value();
    RigPropertyFields fields(reader.Properties());
    fields.Float("rotationStiffness", out.rotationStiffness)
        .Float("positionStiffness", out.positionStiffness)
        .Bool("usesPreferredAngles", out.usesPreferredAngles)
        .Vector("preferredAngles", out.preferredAngles);
    ReadLimit(fields, "limitX", out.limitX);
    ReadLimit(fields, "limitY", out.limitY);
    return ReadLimit(fields, "limitZ", out.limitZ).Finish();
}

template <typename T>
Result<void> ReadEntries(RigSettingsReader& reader, StringView field, usize maxCount,
                         Span<const T>& out) noexcept {
    auto items = reader.Properties().OpenStructArray(field, GeneratedType<T>::Schema());
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    if (items.Value().Count() > maxCount) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto entries = reader.NewArray<T>(items.Value().Count());
    if (!entries) {
        return Result<void>::Failure(entries.Error());
    }

    for (usize index = 0; index < entries.Value().Size(); ++index) {
        auto item = items.Value().Element(index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        RigSettingsReader nested = reader.Nested(item.Value());
        if (auto read = ReadEntry(nested, entries.Value()[index]); !read) {
            return read;
        }
    }

    out = entries.Value();
    return Result<void>::Success();
}

} // namespace

Result<void> ReadFullBodySettings(RigSettingsReader& reader, FullBodyRigSettings& out) noexcept {
    if (auto read = ReadTuning(reader.Properties(), out.tuning); !read) {
        return read;
    }

    if (auto read = ReadEntries(reader, "goals", MaxGoals, out.goals); !read) {
        return read;
    }

    if (auto read = ReadEntries(reader, "bones", MaxBones, out.bones); !read) {
        return read;
    }

    auto excluded = reader.ReadNameArray("excludedBones", MaxBones);
    if (!excluded) {
        return Result<void>::Failure(excluded.Error());
    }

    out.excluded = excluded.Value();
    return Result<void>::Success();
}

} // namespace rocks::rig_nodes
