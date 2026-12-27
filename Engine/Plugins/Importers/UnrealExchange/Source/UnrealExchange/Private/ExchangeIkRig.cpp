#include <UnrealExchange/ExchangeIkRig.h>

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/BodyMoverIkSolverDefinition.generated.h>
#include <IkRig/FullBodyIkSolverDefinition.generated.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/LimbIkSolverDefinition.generated.h>
#include <IkRig/PoleIkSolverDefinition.generated.h>
#include <IkRig/SetTransformIkSolverDefinition.generated.h>
#include <IkRig/StretchLimbIkSolverDefinition.generated.h>

#include "ExchangeFieldReader.h"

// 교환 IK rig → IkRig 변환이다(Docs/Design/UnrealExchange 24.5절).

namespace rocks {

namespace exchange_ik_rig {

using namespace exchange_detail;
using Kind = ExchangeIkSolverKind;

inline constexpr LogCategory LogUnrealExchangeIkRig{"UnrealExchangeIkRig"};

// UE 값 이름이다. Rocks 열거의 차례와 같다.
constexpr StringView AxisNames[] = {"None", "X", "Y", "Z"};
constexpr StringView SquashNames[] = {"None", "Uniform", "Bulge"};
constexpr StringView RootBehaviorNames[] = {"PrePull", "PinToInput", "Free"};
constexpr StringView LimitNames[] = {"Free", "Limited", "Locked"};
static_assert(static_cast<usize>(IkAxis::Z) == 3 &&
                  static_cast<usize>(StretchLimbSquashMode::Bulge) == 2 &&
                  static_cast<usize>(FullBodyIkRootBehavior::Free) == 2 &&
                  static_cast<usize>(FullBodyIkLimitMode::Locked) == 2,
              "the Unreal value names must follow the order of the Rocks values");

// UE EStretchLimbRotationMode다. Rocks는 bool이다.
enum class StretchRotationMode : uint8 {
    None,
    OrientToGoal
};
constexpr StringView StretchRotationNames[] = {"None", "OrientToGoal"};

struct SolverType {
    StringView path;
    // 만드는 객체의 이름이다.
    StringView name;
};

// ExchangeIkSolverKind의 차례다.
constexpr SolverType SolverTypes[] = {
    {"/Script/IKRig.IKRigLimbSolver", "Limb"},
    {"/Script/IKRig.IKRigStretchLimbSolver", "StretchLimb"},
    {"/Script/IKRig.IKRigPoleSolver", "Pole"},
    {"/Script/IKRig.IKRigBodyMoverSolver", "BodyMover"},
    {"/Script/IKRig.IKRigSetTransform", "SetTransform"},
    {"/Script/IKRig.IKRigFullBodyIKSolver", "FullBody"},
};
static_assert(sizeof(SolverTypes) / sizeof(SolverTypes[0]) == ExchangeIkSolverKindCount,
              "the solver types must list every ExchangeIkSolverKind value in order");

TypeId DefinitionType(Kind kind) noexcept {
    switch (kind) {
    case Kind::Limb:
        return TypeIdOf<LimbIkSolverDefinition>();
    case Kind::StretchLimb:
        return TypeIdOf<StretchLimbIkSolverDefinition>();
    case Kind::Pole:
        return TypeIdOf<PoleIkSolverDefinition>();
    case Kind::BodyMover:
        return TypeIdOf<BodyMoverIkSolverDefinition>();
    case Kind::SetTransform:
        return TypeIdOf<SetTransformIkSolverDefinition>();
    case Kind::FullBody:
        return TypeIdOf<FullBodyIkSolverDefinition>();
    }

    return TypeId{};
}

} // namespace exchange_ik_rig

// ExchangeIkRig::Build의 단계들이다.
struct ExchangeIkRigBuilder : exchange_detail::ExchangeMeshContext {
    using Reader = exchange_detail::ExchangeFieldReader;
    using Field = exchange_detail::ExchangeField;

    ExchangeIkRig& out;
    const ExchangeIkRigInput& input;

    Result<void> CorruptRow(ExchangeIkRigRow row, StringView what) noexcept {
        Log::Error(exchange_ik_rig::LogUnrealExchangeIkRig,
                   "Unreal IK rig {Asset}: {Place} has an invalid value", input.asset->objectPath,
                   what);
        return Corrupt(static_cast<uint64>(row));
    }

    Reader MakeReader(ExchangeIkRigRow row, StringView place) noexcept {
        return Reader(*this, input.asset->objectPath, static_cast<uint64>(row), place);
    }

    // value가 배열이면 원소마다 read(원소, 번호)를 부른다. 없는 값은 빈 배열이다.
    template <class Function>
    Result<void> ForEach(JsonValue value, ExchangeIkRigRow row, StringView what,
                         Function&& read) noexcept {
        if (!exchange_detail::OptArray(value)) {
            return CorruptRow(row, what);
        }

        for (usize index = 0; value.IsValid() && index < value.Size(); ++index) {
            if (auto done = read(value.At(index), index); !done) {
                return done;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadSettings() noexcept {
        const JsonValue settings = input.asset->settings;
        const Field fields[] = {
            Field::Ignored("PreviewSkeletalMesh"), Field::Ignored("BoneSize"),
            Field::Ignored("DrawGoals"),           Field::Ignored("GoalSize"),
            Field::Ignored("GoalThickness"),
        };
        Reader reader = MakeReader(ExchangeIkRigRow::EditorValues, "settings");
        reader.SetUnknownDetail(ExchangeUnknownSettingDetail);
        if (auto read = reader.Read(settings, fields); !read) {
            return read;
        }

        constexpr uint64 Row = static_cast<uint64>(ExchangeIkRigRow::PreviewMesh);
        const JsonValue mesh = exchange_detail::Member(settings, "PreviewSkeletalMesh");
        bool present = false;
        if (auto read = DumpReference(mesh, out.previewMesh_, present, Row); !read) {
            return read;
        }

        if (!present || !out.previewMesh_.IsNull()) {
            return Result<void>::Success();
        }

        StringView path;
        (void)exchange_detail::ReadString(exchange_detail::Member(mesh, "objectPath"), path);
        return Warn(AssetDiagnosticCode::MissingUnrealDependency, Row, path);
    }

    Result<void> ReadGoals(JsonValue goals) noexcept {
        return ForEach(goals, ExchangeIkRigRow::Goals, "data.goals",
                       [&](JsonValue item, usize index) noexcept -> Result<void> {
                           StringBuilder<32> place(allocator);
                           if (auto made = place.TryAppendFormat("goals[{}]", index); !made) {
                               return made;
                           }

                           IkRigGoal goal;
                           const Field fields[] = {
                               {"GoalName", goal.name},
                               {"BoneName", goal.bone},
                               // UE의 노드와 컴포넌트가 준 비율이 에셋의 값을 이긴다(IKD12).
                               Field::Ignored("PositionAlpha"),
                               Field::Ignored("RotationAlpha"),
                               Field::Ignored("PreviewMode"),
                               Field::Ignored("SizeMultiplier"),
                               Field::Ignored("ThicknessMultiplier"),
                               Field::Ignored("bExposePosition"),
                               Field::Ignored("bExposeRotation"),
                           };
                           Reader reader = MakeReader(ExchangeIkRigRow::Goals, place.View());
                           if (auto read = reader.Read(item, fields); !read) {
                               return read;
                           }

                           return out.goals_.TryPushBack(goal);
                       });
    }

    Result<void> ReadChains(JsonValue chains) noexcept {
        return ForEach(chains, ExchangeIkRigRow::Chains, "data.chains",
                       [&](JsonValue item, usize index) noexcept -> Result<void> {
                           StringBuilder<32> place(allocator);
                           if (auto made = place.TryAppendFormat("chains[{}]", index); !made) {
                               return made;
                           }

                           IkRigChain chain;
                           const Field fields[] = {
                               {"ChainName", chain.name},
                               Field::Bone("StartBone", chain.startBone),
                               Field::Bone("EndBone", chain.endBone),
                               {"IKGoalName", chain.goal},
                           };
                           Reader reader = MakeReader(ExchangeIkRigRow::Chains, place.View());
                           if (auto read = reader.Read(item, fields); !read) {
                               return read;
                           }

                           return out.chains_.TryPushBack(chain);
                       });
    }

    Result<void> ReadLimb(JsonValue object, Reader& reader, LimbIkSettings& settings) noexcept {
        using namespace exchange_ik_rig;
        LimbIkOptions& options = settings.options;
        const Field fields[] = {
            {"StartBone", settings.startBone},
            {"EndBone", settings.endBone},
            {"GoalName", settings.goal},
            {"ReachPrecision", options.reachPrecision, AtLeast(0.0)},
            {"HingeRotationAxis", options.hingeAxis, AxisNames},
            {"MaxIterations", options.maxIterations, Between(1.0, 100.0)},
            {"bEnableLimit", options.limitsRotation},
            {"MinRotationAngle", options.minRotationAngle, Between(0.0, 90.0)},
            {"bAveragePull", options.averagesPull},
            {"PullDistribution", options.pullDistribution, UnitRange},
            {"ReachStepAlpha", options.reachStepAlpha, UnitRange},
            {"bEnableTwistCorrection", settings.correctsTwist},
            {"EndBoneForwardAxis", settings.endForwardAxis, AxisNames},
        };
        return reader.Read(object, fields);
    }

    Result<void> ReadStretchLimb(JsonValue object, JsonValue bones, Reader& reader,
                                 StretchLimbIkSettings& settings) noexcept {
        using namespace exchange_ik_rig;
        StretchRotationMode rotation = StretchRotationMode::OrientToGoal;
        const Field fields[] = {
            {"StartBone", settings.startBone},
            {"EndBone", settings.endBone},
            {"Goal", settings.goal},
            {"bEnableStretching", settings.allowsStretching},
            {"MaximumStretchDistance", settings.maxStretchDistance},
            {"StretchStartPercent", settings.stretchStartPercent, Between(0.1, 1.0)},
            {"RotationMode", rotation, StretchRotationNames},
            {"RotateEndBoneWithGoal", settings.endRotationAlpha, UnitRange},
            {"Iterations", settings.iterations, Between(0.0, 100.0)},
            {"SquashMode", settings.squashMode, SquashNames},
            {"SquashStrength", settings.squashStrength},
        };
        if (auto read = reader.Read(object, fields); !read) {
            return read;
        }

        settings.orientsToGoal = rotation == StretchRotationMode::OrientToGoal;
        return ForEach(bones, ExchangeIkRigRow::Solvers, "AllBoneSettings",
                       [&](JsonValue item, usize) noexcept -> Result<void> {
                           StretchLimbIkBone bone;
                           const Field boneFields[] = {
                               {"Bone", bone.bone},
                               {"SquashDirection", bone.squashDirection},
                           };
                           if (auto read = reader.Read(item, boneFields); !read) {
                               return read;
                           }

                           return settings.bones.TryPushBack(bone);
                       });
    }

    Result<void> ReadPole(JsonValue object, Reader& reader, PoleIkSettings& settings) noexcept {
        const Field fields[] = {
            {"StartBone", settings.startBone},
            {"EndBone", settings.endBone},
            {"AimAtGoal", settings.goal},
            {"Alpha", settings.alpha, exchange_detail::UnitRange},
        };
        return reader.Read(object, fields);
    }

    // UE의 솔버가 목표마다 따로 적은 본이 rig의 목표와 같은지 본다. Rocks는 rig의 본을 쓴다. item은
    // 솔버의 목표 설정이다.
    Result<void> CheckGoalBone(JsonValue item, Name goal, Name bone, StringView place) noexcept {
        bool differs = false;
        for (const IkRigGoal& rigGoal : out.goals_) {
            differs = differs || (rigGoal.name == goal && rigGoal.bone != bone);
        }

        if (!differs) {
            return Result<void>::Success();
        }

        StringView goalText;
        StringView boneText;
        (void)exchange_detail::ReadString(exchange_detail::Member(item, "Goal"), goalText);
        (void)exchange_detail::ReadString(exchange_detail::Member(item, "BoneName"), boneText);
        Log::Warning(exchange_ik_rig::LogUnrealExchangeIkRig,
                     "Unreal IK rig {Asset}: {Place} moves the goal {Goal} with the bone {Bone}, "
                     "but the rig puts the goal on another bone; the bone of the rig is used",
                     input.asset->objectPath, place, goalText, boneText);
        return Warn(AssetDiagnosticCode::UnsupportedSetting,
                    static_cast<uint64>(ExchangeIkRigRow::Solvers), "BoneName");
    }

    Result<void> ReadBodyMover(JsonValue object, JsonValue goals, Reader& reader, StringView place,
                               BodyMoverIkSettings& settings) noexcept {
        using namespace exchange_ik_rig;
        Vec3& positive = settings.positionPositive;
        Vec3& negative = settings.positionNegative;
        const Field fields[] = {
            {"StartBone", settings.bodyBone},
            {"PositionAlpha", settings.positionAlpha, UnitRange},
            {"PositionPositiveX", positive.x, UnitRange},
            {"PositionNegativeX", negative.x, UnitRange},
            {"PositionPositiveY", positive.y, UnitRange},
            {"PositionNegativeY", negative.y, UnitRange},
            {"PositionPositiveZ", positive.z, UnitRange},
            {"PositionNegativeZ", negative.z, UnitRange},
            {"RotationAlpha", settings.rotationAlpha, UnitRange},
            {"RotateXAlpha", settings.rotationAxisAlpha.x, UnitRange},
            {"RotateYAlpha", settings.rotationAxisAlpha.y, UnitRange},
            {"RotateZAlpha", settings.rotationAxisAlpha.z, UnitRange},
        };
        if (auto read = reader.Read(object, fields); !read) {
            return read;
        }

        return ForEach(goals, ExchangeIkRigRow::Solvers, "AllGoalSettings",
                       [&](JsonValue item, usize) noexcept -> Result<void> {
                           BodyMoverIkGoal goal;
                           Name bone;
                           const Field goalFields[] = {
                               {"Goal", goal.goal},
                               {"BoneName", bone},
                               {"InfluenceMultiplier", goal.influence, Between(0.0, 10.0)},
                           };
                           if (auto read = reader.Read(item, goalFields); !read) {
                               return read;
                           }

                           if (auto checked = CheckGoalBone(item, goal.goal, bone, place);
                               !checked) {
                               return checked;
                           }

                           return settings.goals.TryPushBack(goal);
                       });
    }

    Result<void> ReadSetTransform(JsonValue object, Reader& reader,
                                  SetTransformIkSettings& settings) noexcept {
        using namespace exchange_ik_rig;
        const Field fields[] = {
            {"BoneToAffect", settings.bone},
            {"Goal", settings.goal},
            {"PositionAlpha", settings.positionAlpha, UnitRange},
            {"RotationAlpha", settings.rotationAlpha, UnitRange},
            {"Alpha", settings.alpha, UnitRange},
            {"bPropagateToChildren", settings.movesChildren},
        };
        return reader.Read(object, fields);
    }

    Result<void> ReadFullBodyGoals(JsonValue goals, Reader& reader, StringView place,
                                   FullBodyIkSettings& settings) noexcept {
        using namespace exchange_ik_rig;
        return ForEach(goals, ExchangeIkRigRow::Solvers, "AllGoalSettings",
                       [&](JsonValue item, usize) noexcept -> Result<void> {
                           FullBodyIkGoal goal;
                           Name bone;
                           const Field fields[] = {
                               {"Goal", goal.goal},
                               {"BoneName", bone},
                               {"ChainDepth", goal.chainDepth, AtLeast(0.0)},
                               {"StrengthAlpha", goal.strengthAlpha, UnitRange},
                               {"PullChainAlpha", goal.pullChainAlpha, UnitRange},
                               {"PinRotation", goal.pinRotation, UnitRange},
                           };
                           if (auto read = reader.Read(item, fields); !read) {
                               return read;
                           }

                           if (auto checked = CheckGoalBone(item, goal.goal, bone, place);
                               !checked) {
                               return checked;
                           }

                           return settings.goals.TryPushBack(goal);
                       });
    }

    Result<void> ReadFullBodyBones(JsonValue bones, Reader& reader,
                                   FullBodyIkSettings& settings) noexcept {
        using namespace exchange_ik_rig;
        constexpr exchange_detail::ExchangeFieldRange Minimum = Between(-180.0, 0.0);
        constexpr exchange_detail::ExchangeFieldRange Maximum = Between(0.0, 180.0);
        return ForEach(bones, ExchangeIkRigRow::Solvers, "AllBoneSettings",
                       [&](JsonValue item, usize) noexcept -> Result<void> {
                           FullBodyIkBone bone;
                           const Field fields[] = {
                               {"Bone", bone.bone},
                               {"RotationStiffness", bone.rotationStiffness, UnitRange},
                               {"PositionStiffness", bone.positionStiffness, UnitRange},
                               {"X", bone.limitX.mode, LimitNames},
                               {"MinX", bone.limitX.minimum, Minimum},
                               {"MaxX", bone.limitX.maximum, Maximum},
                               {"Y", bone.limitY.mode, LimitNames},
                               {"MinY", bone.limitY.minimum, Minimum},
                               {"MaxY", bone.limitY.maximum, Maximum},
                               {"Z", bone.limitZ.mode, LimitNames},
                               {"MinZ", bone.limitZ.minimum, Minimum},
                               {"MaxZ", bone.limitZ.maximum, Maximum},
                               {"bUsePreferredAngles", bone.usesPreferredAngles},
                               {"PreferredAngles", bone.preferredAngles},
                           };
                           if (auto read = reader.Read(item, fields); !read) {
                               return read;
                           }

                           return settings.bones.TryPushBack(bone);
                       });
    }

    Result<void> ReadFullBody(JsonValue properties, JsonValue object, Reader& reader,
                              StringView place, FullBodyIkSettings& settings) noexcept {
        using namespace exchange_ik_rig;
        const Field fields[] = {
            {"RootBone", settings.rootBone},
            {"Iterations", settings.iterations, Between(0.0, 1000.0)},
            {"SubIterations", settings.subIterations, Between(0.0, 1000.0)},
            {"MassMultiplier", settings.massMultiplier, Between(0.0, 100.0)},
            {"bAllowStretch", settings.allowsStretch},
            {"RootBehavior", settings.rootBehavior, RootBehaviorNames},
            Field::Ignored("PrePullRootSettings"), // 아래에서 읽는다.
            {"GlobalPullChainAlpha", settings.pullChainAlpha, UnitRange},
            {"MaxAngle", settings.maxAngle, Between(0.0, 45.0)},
            {"OverRelaxation", settings.overRelaxation, Between(1.0, 2.0)},
        };
        if (auto read = reader.Read(object, fields); !read) {
            return read;
        }

        if (const JsonValue pull = Member(object, "PrePullRootSettings"); pull.IsValid()) {
            FullBodyIkRootPrePull& root = settings.rootPrePull;
            const Field pullFields[] = {
                {"RotationAlpha", root.rotationAlpha, UnitRange},
                {"RotationAlphaX", root.rotationAxisAlpha.x, UnitRange},
                {"RotationAlphaY", root.rotationAxisAlpha.y, UnitRange},
                {"RotationAlphaZ", root.rotationAxisAlpha.z, UnitRange},
                {"PositionAlpha", root.positionAlpha, UnitRange},
                {"PositionAlphaX", root.positionAxisAlpha.x, UnitRange},
                {"PositionAlphaY", root.positionAxisAlpha.y, UnitRange},
                {"PositionAlphaZ", root.positionAxisAlpha.z, UnitRange},
            };
            if (auto read = reader.Read(pull, pullFields); !read) {
                return read;
            }
        }

        if (auto read =
                ReadFullBodyGoals(Member(properties, "AllGoalSettings"), reader, place, settings);
            !read) {
            return read;
        }

        return ReadFullBodyBones(Member(properties, "AllBoneSettings"), reader, settings);
    }

    // properties는 솔버 구조의 덤프다.
    Result<void> ReadSolverSettings(JsonValue properties, StringView place,
                                    ExchangeIkSolver& solver) noexcept {
        using namespace exchange_ik_rig;
        const bool hasGoals = solver.kind == Kind::BodyMover || solver.kind == Kind::FullBody;
        const bool hasBones = solver.kind == Kind::StretchLimb || solver.kind == Kind::FullBody;
        // 솔버에 없는 목록은 모르는 키로 둔다.
        const Field fields[] = {
            {"bIsEnabled", solver.isEnabled},
            Field::Ignored("Settings"),
            Field::Ignored(hasGoals ? StringView("AllGoalSettings") : StringView("Settings")),
            Field::Ignored(hasBones ? StringView("AllBoneSettings") : StringView("Settings")),
        };
        Reader reader = MakeReader(ExchangeIkRigRow::Solvers, place);
        if (auto read = reader.Read(properties, fields); !read) {
            return read;
        }

        const JsonValue settings = Member(properties, "Settings");
        switch (solver.kind) {
        case Kind::Limb:
            return ReadLimb(settings, reader, solver.limb);
        case Kind::StretchLimb:
            return ReadStretchLimb(settings, Member(properties, "AllBoneSettings"), reader,
                                   solver.stretchLimb);
        case Kind::Pole:
            return ReadPole(settings, reader, solver.pole);
        case Kind::BodyMover:
            return ReadBodyMover(settings, Member(properties, "AllGoalSettings"), reader, place,
                                 solver.bodyMover);
        case Kind::SetTransform:
            return ReadSetTransform(settings, reader, solver.setTransform);
        case Kind::FullBody:
            return ReadFullBody(properties, settings, reader, place, solver.fullBody);
        }

        return CorruptRow(ExchangeIkRigRow::Solvers, place);
    }

    Result<void> ReadSolver(JsonValue item, usize index) noexcept {
        using namespace exchange_ik_rig;
        StringBuilder<32> place(allocator);
        if (auto made = place.TryAppendFormat("solvers[{}]", index); !made) {
            return made;
        }

        StringView type;
        if (!ReadString(Member(item, "type"), type)) {
            return CorruptRow(ExchangeIkRigRow::Solvers, place.View());
        }

        for (usize kind = 0; kind < ExchangeIkSolverKindCount; ++kind) {
            if (SolverTypes[kind].path != type) {
                continue;
            }

            ExchangeIkSolver solver(allocator);
            solver.kind = static_cast<Kind>(kind);
            if (auto read = ReadSolverSettings(Member(item, "properties"), place.View(), solver);
                !read) {
                return read;
            }

            return out.solvers_.TryPushBack(Move(solver));
        }

        Log::Warning(LogUnrealExchangeIkRig,
                     "Unreal IK rig {Asset}: {Place} is a {Type}, which Rocks does not have; the "
                     "solver is dropped",
                     input.asset->objectPath, place.View(), type);
        return Warn(AssetDiagnosticCode::UnsupportedSetting,
                    static_cast<uint64>(ExchangeIkRigRow::Solvers), type);
    }

    Result<void> ReadExcludedBones(JsonValue bones) noexcept {
        return ForEach(bones, ExchangeIkRigRow::Bones, "data.excludedBones",
                       [&](JsonValue item, usize) noexcept -> Result<void> {
                           StringView text;
                           if (!exchange_detail::ReadString(item, text)) {
                               return CorruptRow(ExchangeIkRigRow::Bones, "data.excludedBones");
                           }

                           auto name = names.TryIntern(text);
                           if (!name) {
                               return name.Error() == ErrorCode::OutOfMemory
                                          ? Result<void>::Failure(name.Error())
                                          : CorruptRow(ExchangeIkRigRow::Bones,
                                                       "data.excludedBones");
                           }

                           return out.excludedBones_.TryPushBack(name.Value());
                       });
    }

    Result<void> Run() noexcept {
        using exchange_detail::Member;
        if (auto read = ReadSettings(); !read) {
            return read;
        }

        const JsonValue data = input.asset->data;
        const Field fields[] = {
            {"pelvisBone", out.pelvisBone_},
            {"rootBone", out.rootBone_},
            // 나머지는 아래에서 읽는다.
            Field::Ignored("goals"),
            Field::Ignored("solvers"),
            Field::Ignored("excludedBones"),
            Field::Ignored("chains"),
        };
        Reader reader = MakeReader(ExchangeIkRigRow::Bones, "data");
        if (auto read = reader.Read(data, fields); !read) {
            return read;
        }

        // 솔버가 목표의 본을 견주므로 목표를 먼저 읽는다.
        if (auto read = ReadGoals(Member(data, "goals")); !read) {
            return read;
        }

        if (auto read = ForEach(
                Member(data, "solvers"), ExchangeIkRigRow::Solvers, "data.solvers",
                [&](JsonValue item, usize index) noexcept { return ReadSolver(item, index); });
            !read) {
            return read;
        }

        if (auto read = ReadExcludedBones(Member(data, "excludedBones")); !read) {
            return read;
        }

        return ReadChains(Member(data, "chains"));
    }
};

// ExchangeIkRig::Write의 단계들이다.
struct ExchangeIkRigWriter {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    ObjectHandle output;
    Allocator& allocator;

    template <class T, class Function>
    Result<void> With(ObjectHandle handle, Function&& function) noexcept {
        auto borrowed = registry.ResolveForWrite<T>(access, handle);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? function(*value.Value()) : Result<void>::Failure(value.Error());
    }

    // handle이 이 rig 안의 kind 솔버면 참이다.
    bool CanReuse(ObjectHandle handle, ExchangeIkSolverKind kind) noexcept {
        auto type = registry.AcquireType(access, handle);
        auto outer = registry.GetOuter(access, handle);
        return type && outer && outer.Value() == output &&
               type.Value().Id() == exchange_ik_rig::DefinitionType(kind);
    }

    static bool Contains(Span<const ObjectHandle> handles, ObjectHandle handle) noexcept {
        for (const ObjectHandle item : handles) {
            if (item == handle) {
                return true;
            }
        }

        return false;
    }

    Result<RootRef<IkSolverDefinition>> Create(ExchangeIkSolverKind kind) noexcept {
        using namespace exchange_ik_rig;
        using Out = Result<RootRef<IkSolverDefinition>>;
        const StringView base = SolverTypes[static_cast<usize>(kind)].name;
        StringBuilder<32> name(allocator);
        for (uint32 number = 0;; ++number) {
            name.Clear();
            auto made =
                number == 0 ? name.TryAppend(base) : name.TryAppendFormat("{}_{}", base, number);
            if (!made) {
                return Out::Failure(made.Error());
            }

            auto taken = registry.IsNameTaken(access, output, name.View());
            if (!taken) {
                return Out::Failure(taken.Error());
            }

            if (!taken.Value()) {
                return registry.NewObject<IkSolverDefinition>(access, DefinitionType(kind), output,
                                                              name.View());
            }
        }
    }

    // out[i]를 solvers[i]의 객체로 채우고 에셋의 목록을 그것으로 바꾼다.
    Result<void> PlaceSolvers(Span<const ExchangeIkSolver> solvers,
                              Array<ObjectHandle>& out) noexcept {
        Array<ObjectHandle> old(allocator);
        if (auto read = With<IkRig>(output,
                                    [&](IkRig& rig) noexcept -> Result<void> {
                                        return old.TryAppend(rig.solvers.View());
                                    });
            !read) {
            return read;
        }

        Array<ObjectHandle> kept(allocator);
        for (usize index = 0; index < solvers.Size(); ++index) {
            const bool reused = index < old.Size() && !Contains(kept.View(), old[index]) &&
                                CanReuse(old[index], solvers[index].kind);
            const ObjectHandle handle = reused ? old[index] : ObjectHandle{};
            if (auto pushed = out.TryPushBack(handle); !pushed) {
                return pushed;
            }

            if (reused) {
                if (auto pushed = kept.TryPushBack(handle); !pushed) {
                    return pushed;
                }
            }
        }

        // 지울 객체의 이름을 새 객체가 쓸 수 있게 먼저 떼고 지운다.
        if (auto detached = AssignSolvers(kept.View()); !detached) {
            return detached;
        }

        for (const ObjectHandle handle : old) {
            auto outer = registry.GetOuter(access, handle);
            const bool owned = outer && outer.Value() == output;
            if (!owned || Contains(kept.View(), handle)) {
                continue;
            }

            if (auto discarded = registry.Discard(access, handle); !discarded) {
                return discarded;
            }
        }

        // 목록에 넣을 때까지 새 객체를 붙들어 둔다.
        Array<RootRef<IkSolverDefinition>> created(allocator);
        for (usize index = 0; index < solvers.Size(); ++index) {
            if (!out[index].IsNull()) {
                continue;
            }

            auto made = Create(solvers[index].kind);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            out[index] = made.Value().Handle();
            if (auto pushed = created.TryPushBack(Move(made.Value())); !pushed) {
                return pushed;
            }
        }

        return AssignSolvers(out.View());
    }

    Result<void> AssignSolvers(Span<const ObjectHandle> handles) noexcept {
        return With<IkRig>(output, [&](IkRig& rig) noexcept -> Result<void> {
            return registry.AssignReferences(access, output, rig.solvers, handles);
        });
    }

    template <class T, class Settings>
    Result<void> WriteSettings(ObjectHandle handle, bool isEnabled, Settings& settings) noexcept {
        return With<T>(handle, [&](T& solver) noexcept -> Result<void> {
            solver.isEnabled = isEnabled;
            solver.settings = Move(settings);
            return Result<void>::Success();
        });
    }

    Result<void> WriteSolver(ObjectHandle handle, ExchangeIkSolver& solver) noexcept {
        using Kind = ExchangeIkSolverKind;
        switch (solver.kind) {
        case Kind::Limb:
            return WriteSettings<LimbIkSolverDefinition>(handle, solver.isEnabled, solver.limb);
        case Kind::StretchLimb:
            return WriteSettings<StretchLimbIkSolverDefinition>(handle, solver.isEnabled,
                                                                solver.stretchLimb);
        case Kind::Pole:
            return WriteSettings<PoleIkSolverDefinition>(handle, solver.isEnabled, solver.pole);
        case Kind::BodyMover:
            return WriteSettings<BodyMoverIkSolverDefinition>(handle, solver.isEnabled,
                                                              solver.bodyMover);
        case Kind::SetTransform:
            return WriteSettings<SetTransformIkSolverDefinition>(handle, solver.isEnabled,
                                                                 solver.setTransform);
        case Kind::FullBody:
            return WriteSettings<FullBodyIkSolverDefinition>(handle, solver.isEnabled,
                                                             solver.fullBody);
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
};

ExchangeIkRig::ExchangeIkRig(Allocator& allocator) noexcept
    : allocator_(&allocator), goals_(allocator), solvers_(allocator), excludedBones_(allocator),
      chains_(allocator), warnings_(allocator) {
}

Result<void> ExchangeIkRig::Build(const ExchangeIkRigInput& input,
                                  ExchangeMeshFailure& failure) noexcept {
    failure = ExchangeMeshFailure{};
    if (input.asset == nullptr || input.registry == nullptr || input.registry->Names() == nullptr ||
        input.asset->exchangeClass != ExchangeClass::IKRigDefinition || started_) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    started_ = true;
    ExchangeIkRigBuilder builder{{failure, *allocator_, *input.registry, input.access,
                                  input.references, *input.registry->Names(), warnings_},
                                 *this,
                                 input};
    return builder.Run();
}

Result<void> ExchangeIkRig::Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle output) noexcept {
    ExchangeIkRigWriter writer{registry, access, output, *allocator_};
    Array<ObjectHandle> objects(*allocator_);
    if (auto placed = writer.PlaceSolvers(solvers_.View(), objects); !placed) {
        return placed;
    }

    for (usize index = 0; index < objects.Size(); ++index) {
        if (auto written = writer.WriteSolver(objects[index], solvers_[index]); !written) {
            return written;
        }
    }

    return writer.With<IkRig>(output, [&](IkRig& rig) noexcept -> Result<void> {
        rig.goals = Move(goals_);
        rig.excludedBones = Move(excludedBones_);
        rig.chains = Move(chains_);
        rig.pelvisBone = pelvisBone_;
        rig.rootBone = rootBone_;
#if ROCKS_WITH_EDITOR_DATA
        return rig.previewMesh.TryAssign(previewMesh_, StringView());
#else
        return Result<void>::Success();
#endif
    });
}

} // namespace rocks
