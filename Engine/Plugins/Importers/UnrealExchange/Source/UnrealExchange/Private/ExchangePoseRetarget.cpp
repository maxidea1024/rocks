#include <UnrealExchange/ExchangePoseRetarget.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/AdditivePoseStepDefinition.generated.h>
#include <PoseRetarget/AlignPoleStepDefinition.generated.h>
#include <PoseRetarget/BlendToSourceGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/CopySourcePoseStepDefinition.generated.h>
#include <PoseRetarget/FilterBoneStepDefinition.generated.h>
#include <PoseRetarget/FloorGoalStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/OffsetGoalStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PinBoneStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetarget/ScaleGoalStepDefinition.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.generated.h>
#include <PoseRetarget/StretchChainStepDefinition.generated.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.generated.h>
#include <PoseRetarget/WeaponGoalStepDefinition.generated.h>

#include "ExchangeObjectList.h"
#include "ExchangeRetargetProfiles.h"

// 교환 리타기터 → PoseRetarget 변환이다(Docs/Design/UnrealExchange 26.4절).

namespace rocks {

namespace exchange_pose_retarget {

using namespace exchange_detail;
using Row = ExchangePoseRetargetRow;
using OpKind = ExchangeRetargetOpKind;
using StepKind = ExchangeRetargetStepKind;
constexpr usize NotFound = NumericLimits<usize>::Max();
constexpr usize PlaceBytes = 32;

inline constexpr LogCategory LogUnrealExchangeRetarget{"UnrealExchangeRetarget"};

// UE 변수의 종류다. Rocks가 받는 것만 있다.
struct VariableType {
    StringView type;
    // type이 Struct일 때의 구조 경로다.
    StringView structPath;
    RetargetGameValueKind kind;
    ExchangeField::Kind field;
};

constexpr VariableType VariableTypes[] = {
    {"Bool", "", RetargetGameValueKind::Bool, ExchangeField::Kind::Bool},
    {"Int32", "", RetargetGameValueKind::Number, ExchangeField::Kind::Int32},
    {"Float", "", RetargetGameValueKind::Number, ExchangeField::Kind::Float},
    {"Double", "", RetargetGameValueKind::Number, ExchangeField::Kind::Float},
    {"Struct", "/Script/CoreUObject.Vector", RetargetGameValueKind::Vector,
     ExchangeField::Kind::Vector},
    {"Struct", "/Script/CoreUObject.Rotator", RetargetGameValueKind::Rotation,
     ExchangeField::Kind::Rotator},
    {"Struct", "/Script/CoreUObject.Quat", RetargetGameValueKind::Rotation,
     ExchangeField::Kind::Quaternion},
};

bool IsStep(OpKind kind) noexcept {
    return static_cast<usize>(kind) < ExchangeRetargetStepKindCount;
}

bool IsGoalStep(OpKind kind) noexcept {
    return IsStep(kind) && IsExchangeRetargetGoalStep(static_cast<StepKind>(kind));
}

// 차례와 관계없이 같은 짝이면 참이다.
bool HasSamePairs(Span<const RetargetChainMap> a, Span<const RetargetChainMap> b) noexcept {
    for (const RetargetChainMap& pair : a) {
        if (FindRetargetSourceChain(b, pair.targetChain) != pair.sourceChain) {
            return false;
        }
    }

    for (const RetargetChainMap& pair : b) {
        if (FindRetargetSourceChain(a, pair.targetChain) != pair.sourceChain) {
            return false;
        }
    }

    return true;
}

} // namespace exchange_pose_retarget

// ExchangePoseRetarget::Build의 단계들이다.
struct ExchangePoseRetargetBuilder : exchange_detail::ExchangeMeshContext {
    using Reader = exchange_detail::ExchangeFieldReader;
    using Field = exchange_detail::ExchangeField;
    using Op = exchange_detail::ExchangeRetargetOp;

    ExchangePoseRetarget& out;
    const ExchangePoseRetargetInput& input;
    Array<Op> ops;
    Array<exchange_detail::ExchangeRetargetVariable> variables;
    // 에셋이 고른 pose다. pose op이 덮기 전의 것이다.
    Name plainSourcePose;
    Name plainTargetPose;
    Name currentProfile;

    ExchangePoseRetargetBuilder(ExchangeMeshContext&& context, ExchangePoseRetarget& output,
                                const ExchangePoseRetargetInput& source) noexcept
        : ExchangeMeshContext(context), out(output), input(source), ops(context.allocator),
          variables(context.allocator) {
    }

    Reader MakeReader(ExchangePoseRetargetRow row, StringView place) noexcept {
        return Reader(*this, input.asset->objectPath, static_cast<uint64>(row), place);
    }

    // op을 옮기며 바뀌는 것을 알린다. key는 정적이거나 문서의 글자다.
    Result<void> WarnOp(ExchangePoseRetargetRow row, const Op& op, StringView key,
                        StringView reason) noexcept {
        auto name = names.Acquire(op.step.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        Log::Warning(exchange_pose_retarget::LogUnrealExchangeRetarget,
                     "Unreal retargeter {Asset}: the op {Op}: {Reason} ({Key})",
                     input.asset->objectPath, name.Value().View(), reason, key);
        return Warn(AssetDiagnosticCode::UnsupportedSetting, static_cast<uint64>(row), key);
    }

    // object의 key가 가리키는 에셋이다. 가리키지만 references에 없으면 비우고 경고한다.
    Result<void> ReadReference(JsonValue object, StringView key, ExchangePoseRetargetRow row,
                               AssetId& id, bool& present) noexcept {
        const JsonValue value = exchange_detail::Member(object, key);
        if (auto read = DumpReference(value, id, present, static_cast<uint64>(row)); !read) {
            return read;
        }

        if (!present || !id.IsNull()) {
            return Result<void>::Success();
        }

        StringView path;
        (void)exchange_detail::ReadString(exchange_detail::Member(value, "objectPath"), path);
        return Warn(AssetDiagnosticCode::MissingUnrealDependency, static_cast<uint64>(row), path);
    }

    Result<void> ReadSettings() noexcept {
        using Row = ExchangePoseRetargetRow;
        // PoseRetargetPreview::targetScale이 받는 가장 작은 값이다.
        constexpr double LeastPreviewScale = 0.0001;
        const JsonValue settings = input.asset->settings;
        PoseRetargetPreview& preview = out.preview_;
        const Field sourceColor[] = {{"R", preview.sourceColor.r},
                                     {"G", preview.sourceColor.g},
                                     {"B", preview.sourceColor.b},
                                     {"A", preview.sourceColor.a}};
        const Field targetColor[] = {{"R", preview.targetColor.r},
                                     {"G", preview.targetColor.g},
                                     {"B", preview.targetColor.b},
                                     {"A", preview.targetColor.a}};
        const Field fields[] = {
            // 아래에서 읽는다.
            Field::Ignored("SourceIKRigAsset"),
            Field::Ignored("TargetIKRigAsset"),
            Field::Ignored("SourcePreviewMesh"),
            Field::Ignored("TargetPreviewMesh"),
            // 편집기의 화면에만 쓴다.
            {"SourceMeshOffset", preview.sourceOffset},
            {"TargetMeshOffset", preview.targetOffset},
            {"TargetMeshScale", preview.targetScale, exchange_detail::AtLeast(LeastPreviewScale)},
            {"bShowSourceMesh", preview.showsSourceMesh},
            {"bShowTargetMesh", preview.showsTargetMesh},
            {"bShowSourceSkeleton", preview.showsSourceSkeleton},
            {"bShowTargetSkeleton", preview.showsTargetSkeleton},
            {"bOverrideSourceSkeletonColor", preview.overridesSourceColor},
            {"SourceOverideColor", Span<const Field>(sourceColor)},
            {"bOverrideTargetSkeletonColor", preview.overridesTargetColor},
            {"TargetOverideColor", Span<const Field>(targetColor)},
            {"bIgnoreRootLockInPreview", preview.ignoresRootLock},
            {"bDebugDraw", preview.showsDebug},
            {"bProfileOps", preview.timesSteps},
            // 본의 크기는 에셋이 아니라 사용자 설정이다.
            Field::Ignored("BoneDrawSize"),
        };
        Reader reader = MakeReader(Row::EditorValues, "settings");
        reader.SetUnknownDetail(ExchangeUnknownSettingDetail);
        if (auto read = reader.Read(settings, fields); !read) {
            return read;
        }

        const struct {
            StringView key;
            ExchangePoseRetargetRow row;
            AssetId& id;
        } references[] = {
            {"SourceIKRigAsset", Row::Rigs, out.sourceRig_},
            {"TargetIKRigAsset", Row::Rigs, out.targetRig_},
            {"SourcePreviewMesh", Row::PreviewMeshes, out.sourcePreviewMesh_},
            {"TargetPreviewMesh", Row::PreviewMeshes, out.targetPreviewMesh_},
        };
        for (const auto& item : references) {
            bool present = false;
            if (auto read = ReadReference(settings, item.key, item.row, item.id, present); !read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadPoses(JsonValue poses, StringView key, Array<RetargetPose>& list) noexcept {
        using Row = ExchangePoseRetargetRow;
        Reader top = MakeReader(Row::Poses, "data");
        return top.ReadList(poses, key, [&](JsonValue item, usize index) noexcept -> Result<void> {
            StringBuilder<exchange_pose_retarget::PlaceBytes> place(allocator);
            if (auto made = place.TryAppendFormat("{}[{}]", key, index); !made) {
                return made;
            }

            RetargetPose pose(allocator);
            const Field fields[] = {
                {"name", pose.name},
                {"RootTranslationOffset", pose.pelvisOffset},
                Field::Ignored("bones"),
            };
            Reader reader = MakeReader(Row::Poses, place.View());
            if (auto read = reader.Read(item, fields); !read) {
                return read;
            }

            auto read =
                reader.ReadList(exchange_detail::Member(item, "bones"), "bones",
                                [&](JsonValue bone, usize) noexcept -> Result<void> {
                                    RetargetBoneRotation turn;
                                    const Field boneFields[] = {
                                        {"name", turn.bone},
                                        Field::Quaternion("rotation", turn.rotation),
                                    };
                                    auto done = reader.Read(bone, boneFields);
                                    return done ? pose.rotations.TryPushBack(turn) : Move(done);
                                });
            return read ? list.TryPushBack(Move(pose)) : Move(read);
        });
    }

    // op의 rig를 본다. 대상 rig와 같으면 비워 둔다. UE에서 rig가 없어 멈추는 것은 IK op뿐이다. 다른
    // op은 대상 rig의 사슬을 쓴다(FRetargeterBoneChains::GetResolvedBoneChains).
    Result<void> ReadOpRig(JsonValue settings, Op& op) noexcept {
        using Row = ExchangePoseRetargetRow;
        constexpr StringView Key = "IKRigAsset";
        AssetId rig;
        bool present = false;
        if (auto read = ReadReference(settings, Key, Row::Ops, rig, present); !read) {
            return read;
        }

        const bool isIk = op.kind == exchange_detail::ExchangeRetargetOpKind::Ik;
        if (rig.IsNull() && isIk) {
            op.isBlocked = true;
            op.isUeEnabled = false;
            op.step.isEnabled = false;
            // 없는 rig는 앞에서 알렸다.
            return present ? Result<void>::Success()
                           : WarnOp(Row::Ops, op, Key,
                                    "it has no IK rig, so it does nothing; the step is disabled");
        }

        if (rig.IsNull() || rig == out.targetRig_) {
            return Result<void>::Success();
        }

        if (isIk) {
            op.step.rig = rig;
            return Result<void>::Success();
        }

        return WarnOp(Row::Ops, op, Key,
                      "it reads the chains of another IK rig; the target IK rig is used");
    }

    // rig의 목표가 가진 세기를 읽는다. 쓸지는 목표 op까지 읽은 뒤에 정한다(ApplyRigGoals).
    Result<void> ReadRigGoals(JsonValue goals, Reader& reader, Op& op) noexcept {
        return reader.ReadList(goals, "goals", [&](JsonValue item, usize) noexcept -> Result<void> {
            exchange_detail::ExchangeRetargetRigGoal goal;
            const Field fields[] = {
                {"chain", goal.chain},
                {"PositionAlpha", goal.position, exchange_detail::UnitRange},
                {"RotationAlpha", goal.rotation, exchange_detail::UnitRange},
            };
            if (auto read = reader.Read(item, fields); !read) {
                return read;
            }

            return goal.position == 1.0f && goal.rotation == 1.0f ? Result<void>::Success()
                                                                  : op.rigGoals.TryPushBack(goal);
        });
    }

    static Result<void> FindOrAddRow(Op& op, Name chain, usize& row) noexcept {
        row = op.FindRow(chain);
        if (row != exchange_pose_retarget::NotFound) {
            return Result<void>::Success();
        }

        row = op.RowCount();
        if (auto added = op.AddRow(); !added) {
            return added;
        }

        op.SetRowChain(row, chain);
        return Result<void>::Success();
    }

    Result<void> ReadOp(JsonValue item, usize index) noexcept {
        using namespace exchange_pose_retarget;
        StringBuilder<PlaceBytes> place(allocator);
        if (auto made = place.TryAppendFormat("ops[{}]", index); !made) {
            return made;
        }

        const Field fields[] = {
            Field::Ignored("type"),
            Field::Ignored("properties"),
            Field::Ignored("goals"),
        };
        Reader reader = MakeReader(Row::Ops, place.View());
        if (auto read = reader.Read(item, fields); !read) {
            return read;
        }

        StringView type;
        if (!ReadString(Member(item, "type"), type)) {
            return Corrupt(static_cast<uint64>(Row::Ops));
        }

        const JsonValue properties = Member(item, "properties");
        Op op(allocator);
        const Field opFields[] = {
            {"Name", op.step.name},
            {"ParentOpName", op.parentName},
            Field::Ignored("Settings"),
            Field::Ignored("ChainMapping"),
        };
        usize kind = 0;
        while (kind < ExchangeRetargetOpKindCount && ExchangeRetargetOpTypes[kind].path != type) {
            ++kind;
        }

        // 모르는 op에는 UE의 다른 플러그인이 더한 칸이 있다. 이름만 읽는다.
        if (kind == ExchangeRetargetOpKindCount) {
            const JsonValue name = Member(properties, "Name");
            if (name.IsValid()) {
                if (auto read = reader.ReadField(name, opFields[0]); !read) {
                    return read;
                }
            }

            return WarnOp(Row::Ops, op, type,
                          "Rocks does not have an op of this type; the op is dropped");
        }

        op.kind = static_cast<OpKind>(kind);
        if (auto read = reader.Read(properties, opFields); !read) {
            return read;
        }

        const JsonValue settings = Member(properties, "Settings");
        if (auto read = ReadRetargetOpSettings(settings, reader, op); !read) {
            return read;
        }

        Reader chains = MakeReader(Row::ChainMap, place.View());
        const JsonValue own = Member(settings, "ChainMapping");
        if (auto read = ReadRetargetChainMap(
                own.IsValid() ? own : Member(properties, "ChainMapping"), chains, op);
            !read) {
            return read;
        }

        if (auto read = ReadOpRig(settings, op); !read) {
            return read;
        }

        if (op.kind == OpKind::Ik) {
            if (auto read = ReadRigGoals(Member(item, "goals"), reader, op); !read) {
                return read;
            }
        }

        return ops.TryPushBack(Move(op));
    }

    // 목표 op을 그 IK op에 잇는다. 이을 곳이 없으면 뺀다.
    Result<void> LinkGoalOps() noexcept {
        using namespace exchange_pose_retarget;
        for (usize index = 0; index < ops.Size(); ++index) {
            Op& op = ops[index];
            if (!IsGoalStep(op.kind)) {
                continue;
            }

            for (usize parent = 0; parent < ops.Size(); ++parent) {
                if (ops[parent].kind == OpKind::Ik && op.parentName != Name{} &&
                    ops[parent].step.name == op.parentName) {
                    op.step.parent = parent;
                    break;
                }
            }

            if (op.step.parent != ExchangeRetargetStep::NoParent) {
                continue;
            }

            op.isDropped = true;
            if (auto warned = WarnOp(Row::Ops, op, "ParentOpName",
                                     "it does not belong to an IK op, so it does nothing; the op "
                                     "is dropped");
                !warned) {
                return warned;
            }
        }

        return Result<void>::Success();
    }

    // ik에 딸린 켜진 목표 op이 chain의 목표를 정하면 참이다. UE의 목표 op은 세기를 1로 쓴다.
    bool HasGoalOp(usize ik, Name chain) const noexcept {
        using namespace exchange_pose_retarget;
        for (const Op& goals : ops) {
            if (goals.kind == OpKind::ChainGoal && !goals.isDropped && goals.isUeEnabled &&
                goals.step.parent == ik && goals.FindRow(chain) != NotFound) {
                return true;
            }
        }

        return false;
    }

    Result<void> ApplyRigGoals() noexcept {
        for (usize index = 0; index < ops.Size(); ++index) {
            Op& ik = ops[index];
            for (const exchange_detail::ExchangeRetargetRigGoal& goal : ik.rigGoals) {
                if (HasGoalOp(index, goal.chain)) {
                    continue;
                }

                usize row = 0;
                if (auto found = FindOrAddRow(ik, goal.chain, row); !found) {
                    return found;
                }

                ik.goalAlphas[row].rigPosition = goal.position;
                ik.goalAlphas[row].rigRotation = goal.rotation;
                ik.Finish();
            }
        }

        return Result<void>::Success();
    }

    // UE는 목표 op이 끈 사슬을 풀지 않는다. Rocks는 IK step의 줄이 끈다.
    Result<void> ApplyGoalSwitches() noexcept {
        using namespace exchange_pose_retarget;
        for (const Op& goals : ops) {
            if (goals.kind != OpKind::ChainGoal || goals.isDropped || !goals.isUeEnabled) {
                continue;
            }

            Op& ik = ops[goals.step.parent];
            for (usize row = 0; row < goals.goalsEnabled.Size(); ++row) {
                if (goals.goalsEnabled[row]) {
                    continue;
                }

                usize target = 0;
                if (auto found = FindOrAddRow(ik, goals.RowChain(row), target); !found) {
                    return found;
                }

                ik.step.ik.chains[target].isEnabled = false;
            }
        }

        return Result<void>::Success();
    }

    // 사슬의 짝은 에셋에 하나다. FK op의 것을 쓰고, 없으면 앞의 op의 것이다.
    Result<void> ChooseChainMap() noexcept {
        using namespace exchange_pose_retarget;
        const Op* chosen = nullptr;
        for (const Op& op : ops) {
            const bool isBetter =
                chosen == nullptr || (op.kind == OpKind::Chain && chosen->kind != OpKind::Chain);
            if (!op.isDropped && !op.chainMap.IsEmpty() && isBetter) {
                chosen = &op;
            }
        }

        if (chosen == nullptr) {
            return Result<void>::Success();
        }

        for (const RetargetChainMap& pair : chosen->chainMap) {
            if (pair.targetChain == Name{} || pair.sourceChain == Name{}) {
                continue;
            }

            if (auto pushed = out.chainMap_.TryPushBack(pair); !pushed) {
                return pushed;
            }
        }

        for (const Op& op : ops) {
            if (op.isDropped || op.chainMap.IsEmpty() ||
                HasSamePairs(op.chainMap.View(), chosen->chainMap.View())) {
                continue;
            }

            if (auto warned = WarnOp(Row::ChainMap, op, "ChainMapping",
                                     "it maps the chains differently from the op Rocks reads; its "
                                     "own map is not imported");
                !warned) {
                return warned;
            }
        }

        return Result<void>::Success();
    }

    // step이 아니라 에셋의 값이 되는 op들이다.
    Result<void> ApplyAssetOps() noexcept {
        using namespace exchange_pose_retarget;
        out.sourcePose_ = plainSourcePose;
        out.targetPose_ = plainTargetPose;
        bool hasScale = false;
        bool hasPose = false;
        for (Op& op : ops) {
            if (op.kind == OpKind::Curves && op.isUeEnabled) {
                out.curves_.copiesSource = out.curves_.copiesSource || op.copiesCurves;
                if (op.mapsCurves) {
                    if (auto added = out.curves_.maps.TryAppend(op.curveMaps.View()); !added) {
                        return added;
                    }
                }
            }

            const bool isScale = op.kind == OpKind::SourceScale;
            const bool isPose = op.kind == OpKind::PoseChoice;
            if ((isScale && hasScale) || (isPose && hasPose)) {
                op.isDropped = true;
                if (auto warned = WarnOp(Row::Ops, op, "Settings",
                                         "Rocks has one such setting in the asset; only the first "
                                         "op is imported");
                    !warned) {
                    return warned;
                }

                continue;
            }

            if (isScale) {
                hasScale = true;
                out.sourceScale_ = op.isUeEnabled ? op.sourceScale : RetargetSourceScale{};
            }

            if (isPose) {
                hasPose = true;
                if (op.overridesSourcePose && op.sourcePose != Name{}) {
                    out.sourcePose_ = op.sourcePose;
                }

                if (op.overridesTargetPose && op.targetPose != Name{}) {
                    out.targetPose_ = op.targetPose;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadVariables(JsonValue list) noexcept {
        using namespace exchange_pose_retarget;
        Reader reader = MakeReader(Row::Variables, "variables");
        return reader.ReadList(
            list, "variables", [&](JsonValue item, usize) noexcept -> Result<void> {
                ExchangeRetargetVariable variable;
                const Field fields[] = {
                    {"name", variable.name},
                    Field::Ignored("type"),
                    Field::Ignored("struct"),
                    Field::Ignored("value"),
                };
                if (auto read = reader.Read(item, fields); !read) {
                    return read;
                }

                StringView type;
                StringView structPath;
                if (!ReadString(Member(item, "type"), type)) {
                    return Corrupt(static_cast<uint64>(Row::Variables));
                }

                (void)ReadString(Member(item, "struct"), structPath);
                for (const VariableType& known : VariableTypes) {
                    if (known.type != type ||
                        (!known.structPath.IsEmpty() && known.structPath != structPath)) {
                        continue;
                    }

                    variable.kind = known.kind;
                    variable.type = known.field;
                    variable.value = Member(item, "value");
                    RetargetGameValueInfo info;
                    info.name = variable.name;
                    info.kind = variable.kind;
                    auto pushed = variables.TryPushBack(variable);
                    return pushed ? out.gameValues_.TryPushBack(info) : Move(pushed);
                }

                StringView name;
                (void)ReadString(Member(item, "name"), name);
                Log::Warning(
                    LogUnrealExchangeRetarget,
                    "Unreal retargeter {Asset}: the variable {Name} is a {Type}, which Rocks "
                    "game values cannot hold; it is dropped",
                    input.asset->objectPath, name, structPath.IsEmpty() ? type : structPath);
                return Warn(AssetDiagnosticCode::UnsupportedSetting,
                            static_cast<uint64>(Row::Variables), name);
            });
    }

    Result<void> ReadProfiles(JsonValue data) noexcept {
        using namespace exchange_pose_retarget;
        const ExchangeRetargetBase base{input.asset->objectPath,
                                        ops.View(),
                                        variables.View(),
                                        out.targetRig_,
                                        {plainSourcePose, plainTargetPose}};
        ExchangeRetargetProfileReader reader(*this, base);
        if (auto read =
                reader.ReadProfiles(Member(data, "profiles"), currentProfile, out.profiles_);
            !read) {
            return read;
        }

        const usize count = out.profiles_.Size();
        if (auto read = reader.ReadOverrideSets(Member(data, "overrideSets"), out.profiles_);
            !read) {
            return read;
        }

        return RenameProfiles(count);
    }

    bool HasProfile(Name name) const noexcept {
        for (const RetargetProfile& profile : out.profiles_) {
            if (profile.name == name) {
                return true;
            }
        }

        return false;
    }

    // UE는 프로필과 오버라이드 묶음의 이름을 따로 센다. 겹치면 앞의 count개인 프로필의 이름을
    // 바꾼다.
    Result<void> RenameProfiles(usize count) noexcept {
        using namespace exchange_pose_retarget;
        for (usize index = 0; index < count; ++index) {
            bool isTaken = false;
            for (usize other = count; other < out.profiles_.Size(); ++other) {
                isTaken = isTaken || out.profiles_[other].name == out.profiles_[index].name;
            }

            if (!isTaken) {
                continue;
            }

            auto old = names.Acquire(out.profiles_[index].name);
            if (!old) {
                return Result<void>::Failure(old.Error());
            }

            StringBuilder<64> text(allocator);
            Name renamed;
            for (uint32 number = 0; renamed == Name{} || HasProfile(renamed); ++number) {
                text.Clear();
                auto made = number == 0 ? text.TryAppendFormat("{} Settings", old.Value().View())
                                        : text.TryAppendFormat("{} Settings {}", old.Value().View(),
                                                               number);
                if (!made) {
                    return made;
                }

                auto interned = names.TryIntern(text.View());
                if (!interned) {
                    return Result<void>::Failure(interned.Error());
                }

                renamed = interned.Value();
            }

            out.profiles_[index].name = renamed;
            Log::Warning(LogUnrealExchangeRetarget,
                         "Unreal retargeter {Asset}: the profile {Name} has the name of an "
                         "override set; it is imported as {NewName}",
                         input.asset->objectPath, old.Value().View(), text.View());
            if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting,
                                   static_cast<uint64>(Row::Profiles), "profiles");
                !warned) {
                return warned;
            }
        }

        return Result<void>::Success();
    }

    // 뺀 op과 step이 아닌 op을 지우고 step의 목록을 만든다.
    Result<void> MakeSteps() noexcept {
        using namespace exchange_pose_retarget;
        Array<usize> places(allocator);
        usize count = 0;
        for (const Op& op : ops) {
            const bool isUsed = IsStep(op.kind) && !op.isDropped;
            if (auto pushed = places.TryPushBack(isUsed ? count : NotFound); !pushed) {
                return pushed;
            }

            count += isUsed ? 1 : 0;
        }

        for (usize index = 0; index < ops.Size(); ++index) {
            if (places[index] == NotFound) {
                continue;
            }

            ExchangeRetargetStep& step = ops[index].step;
            step.kind = static_cast<StepKind>(ops[index].kind);
            step.parent =
                step.parent == ExchangeRetargetStep::NoParent ? step.parent : places[step.parent];
            if (auto pushed = out.steps_.TryPushBack(Move(step)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Run() noexcept {
        using namespace exchange_pose_retarget;
        if (auto read = ReadSettings(); !read) {
            return read;
        }

        const JsonValue data = input.asset->data;
        const Field fields[] = {
            {"sourcePose", plainSourcePose},
            {"targetPose", plainTargetPose},
            {"currentProfile", currentProfile},
            // 나머지는 아래에서 읽는다.
            Field::Ignored("sourcePoses"),
            Field::Ignored("targetPoses"),
            Field::Ignored("ops"),
            Field::Ignored("profiles"),
            Field::Ignored("overrideSets"),
            Field::Ignored("variables"),
        };
        Reader reader = MakeReader(Row::Choices, "data");
        if (auto read = reader.Read(data, fields); !read) {
            return read;
        }

        if (auto read = ReadPoses(Member(data, "sourcePoses"), "sourcePoses", out.sourcePoses_);
            !read) {
            return read;
        }

        if (auto read = ReadPoses(Member(data, "targetPoses"), "targetPoses", out.targetPoses_);
            !read) {
            return read;
        }

        Reader opReader = MakeReader(Row::Ops, "data");
        if (auto read = opReader.ReadList(
                Member(data, "ops"), "ops",
                [&](JsonValue item, usize index) noexcept { return ReadOp(item, index); });
            !read) {
            return read;
        }

        if (auto linked = LinkGoalOps(); !linked) {
            return linked;
        }

        if (auto applied = ApplyRigGoals(); !applied) {
            return applied;
        }

        if (auto applied = ApplyGoalSwitches(); !applied) {
            return applied;
        }

        if (auto chosen = ChooseChainMap(); !chosen) {
            return chosen;
        }

        if (auto applied = ApplyAssetOps(); !applied) {
            return applied;
        }

        if (auto read = ReadVariables(Member(data, "variables")); !read) {
            return read;
        }

        if (auto read = ReadProfiles(data); !read) {
            return read;
        }

        return MakeSteps();
    }
};

// ExchangePoseRetarget::Write의 단계들이다.
struct ExchangePoseRetargetWriter : exchange_detail::ExchangeObjectWriter {
    Span<const ExchangeRetargetRig> rigs;

    ObjectHandle FindRig(AssetId id) const noexcept {
        for (const ExchangeRetargetRig& rig : rigs) {
            if (!id.IsNull() && rig.id == id) {
                return rig.object;
            }
        }

        return ObjectHandle{};
    }

    static TypeId DefinitionType(ExchangeRetargetStepKind kind) noexcept {
        using Kind = ExchangeRetargetStepKind;
        switch (kind) {
        case Kind::Pelvis:
            return TypeIdOf<PelvisRetargetStepDefinition>();
        case Kind::Chain:
            return TypeIdOf<ChainRetargetStepDefinition>();
        case Kind::Ik:
            return TypeIdOf<IkRetargetStepDefinition>();
        case Kind::StretchChain:
            return TypeIdOf<StretchChainStepDefinition>();
        case Kind::AlignPole:
            return TypeIdOf<AlignPoleStepDefinition>();
        case Kind::PinBone:
            return TypeIdOf<PinBoneStepDefinition>();
        case Kind::CopySourcePose:
            return TypeIdOf<CopySourcePoseStepDefinition>();
        case Kind::FilterBone:
            return TypeIdOf<FilterBoneStepDefinition>();
        case Kind::AdditivePose:
            return TypeIdOf<AdditivePoseStepDefinition>();
        case Kind::RootMotion:
            return TypeIdOf<RootMotionStepDefinition>();
        case Kind::ChainGoal:
            return TypeIdOf<ChainGoalStepDefinition>();
        case Kind::BlendToSourceGoal:
            return TypeIdOf<BlendToSourceGoalStepDefinition>();
        case Kind::OffsetGoal:
            return TypeIdOf<OffsetGoalStepDefinition>();
        case Kind::ScaleGoal:
            return TypeIdOf<ScaleGoalStepDefinition>();
        case Kind::WeaponGoal:
            return TypeIdOf<WeaponGoalStepDefinition>();
        case Kind::StrideWarpGoal:
            return TypeIdOf<StrideWarpGoalStepDefinition>();
        case Kind::SpeedPlantGoal:
            return TypeIdOf<SpeedPlantGoalStepDefinition>();
        case Kind::FloorGoal:
            return TypeIdOf<FloorGoalStepDefinition>();
        }

        return TypeId{};
    }

    template <class T, class Settings>
    Result<void> WriteSettings(ObjectHandle handle, ExchangeRetargetStep& step,
                               Settings& settings) noexcept {
        return With<T>(handle, [&](T& definition) noexcept -> Result<void> {
            definition.name = step.name;
            definition.isEnabled = step.isEnabled;
            definition.lodLimit = step.lodLimit;
            definition.settings = Move(settings);
            return Result<void>::Success();
        });
    }

    Result<void> WriteStep(ObjectHandle handle, ExchangeRetargetStep& step) noexcept {
        using Kind = ExchangeRetargetStepKind;
        switch (step.kind) {
        case Kind::Pelvis:
            return WriteSettings<PelvisRetargetStepDefinition>(handle, step, step.pelvis);
        case Kind::Chain:
            return WriteSettings<ChainRetargetStepDefinition>(handle, step, step.chain);
        case Kind::Ik: {
            auto written = WriteSettings<IkRetargetStepDefinition>(handle, step, step.ik);
            return written ? SetRig<IkRetargetStepDefinition>(
                                 handle, &IkRetargetStepDefinition::rig, step.rig)
                           : Move(written);
        }
        case Kind::StretchChain:
            return WriteSettings<StretchChainStepDefinition>(handle, step, step.stretchChain);
        case Kind::AlignPole:
            return WriteSettings<AlignPoleStepDefinition>(handle, step, step.alignPole);
        case Kind::PinBone:
            return WriteSettings<PinBoneStepDefinition>(handle, step, step.pinBone);
        case Kind::CopySourcePose:
            return WriteSettings<CopySourcePoseStepDefinition>(handle, step, step.copySourcePose);
        case Kind::FilterBone:
            return WriteSettings<FilterBoneStepDefinition>(handle, step, step.filterBone);
        case Kind::AdditivePose:
            return WriteSettings<AdditivePoseStepDefinition>(handle, step, step.additivePose);
        case Kind::RootMotion:
            return WriteSettings<RootMotionStepDefinition>(handle, step, step.rootMotion);
        case Kind::ChainGoal:
            return WriteSettings<ChainGoalStepDefinition>(handle, step, step.chainGoal);
        case Kind::BlendToSourceGoal:
            return WriteSettings<BlendToSourceGoalStepDefinition>(handle, step,
                                                                  step.blendToSourceGoal);
        case Kind::OffsetGoal:
            return WriteSettings<OffsetGoalStepDefinition>(handle, step, step.offsetGoal);
        case Kind::ScaleGoal:
            return WriteSettings<ScaleGoalStepDefinition>(handle, step, step.scaleGoal);
        case Kind::WeaponGoal:
            return WriteSettings<WeaponGoalStepDefinition>(handle, step, step.weaponGoal);
        case Kind::StrideWarpGoal:
            return WriteSettings<StrideWarpGoalStepDefinition>(handle, step, step.strideWarpGoal);
        case Kind::SpeedPlantGoal:
            return WriteSettings<SpeedPlantGoalStepDefinition>(handle, step, step.speedPlantGoal);
        case Kind::FloorGoal:
            return WriteSettings<FloorGoalStepDefinition>(handle, step, step.floorGoal);
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    template <class Owner>
    Result<void> SetRig(ObjectHandle owner, ObjectRef<IkRig> Owner::* field, AssetId id) noexcept {
        return With<Owner>(owner, [&](Owner& value) noexcept -> Result<void> {
            return registry.SetReference(access, owner, value.*field, FindRig(id));
        });
    }

    // parent가 가진 step을 owner의 목록 list에 두고 값을 쓴다.
    template <class Owner, class Item>
    Result<void> WriteList(ObjectHandle owner, ObjectRefArray<Item> Owner::* list, usize parent,
                           Array<ExchangeRetargetStep>& steps, Array<ObjectHandle>& out) noexcept {
        using namespace exchange_detail;
        Array<ExchangeListedObject> wanted(allocator);
        for (const ExchangeRetargetStep& step : steps) {
            if (step.parent != parent) {
                continue;
            }

            const StringView name = ExchangeRetargetOpTypes[static_cast<usize>(step.kind)].name;
            if (auto pushed = wanted.TryPushBack({DefinitionType(step.kind), name}); !pushed) {
                return pushed;
            }
        }

        if (auto placed = Place(owner, list, wanted.View(), out); !placed) {
            return placed;
        }

        usize next = 0;
        for (ExchangeRetargetStep& step : steps) {
            if (step.parent != parent) {
                continue;
            }

            if (auto written = WriteStep(out[next++], step); !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }
};

ExchangePoseRetarget::ExchangePoseRetarget(Allocator& allocator) noexcept
    : allocator_(&allocator), sourcePoses_(allocator), targetPoses_(allocator),
      chainMap_(allocator), steps_(allocator), curves_(allocator), profiles_(allocator),
      gameValues_(allocator), warnings_(allocator) {
}

Result<void> ExchangePoseRetarget::Build(const ExchangePoseRetargetInput& input,
                                         ExchangeMeshFailure& failure) noexcept {
    failure = ExchangeMeshFailure{};
    if (input.asset == nullptr || input.registry == nullptr || input.registry->Names() == nullptr ||
        input.asset->exchangeClass != ExchangeClass::IKRetargeter || started_) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    started_ = true;
    ExchangePoseRetargetBuilder builder({failure, *allocator_, *input.registry, input.access,
                                         input.references, *input.registry->Names(), warnings_},
                                        *this, input);
    return builder.Run();
}

Result<void> ExchangePoseRetarget::CollectRigs(Array<ExchangeRetargetRig>& out) const noexcept {
    const auto add = [&](AssetId id) noexcept -> Result<void> {
        for (const ExchangeRetargetRig& rig : out) {
            if (rig.id == id) {
                return Result<void>::Success();
            }
        }

        return id.IsNull() ? Result<void>::Success() : out.TryPushBack({id, ObjectHandle{}});
    };
    if (auto added = add(sourceRig_); !added) {
        return added;
    }

    if (auto added = add(targetRig_); !added) {
        return added;
    }

    for (const ExchangeRetargetStep& step : steps_) {
        if (auto added = add(step.rig); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangePoseRetarget::Write(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle output,
                                         Span<const ExchangeRetargetRig> rigs) noexcept {
    ExchangePoseRetargetWriter writer{{registry, access, *allocator_}, rigs};
    Array<ObjectHandle> objects(*allocator_);
    if (auto written = writer.WriteList(output, &PoseRetarget::steps,
                                        ExchangeRetargetStep::NoParent, steps_, objects);
        !written) {
        return written;
    }

    // 목표 step은 IK step 객체의 하위 객체다.
    usize next = 0;
    for (usize index = 0; index < steps_.Size(); ++index) {
        if (steps_[index].parent != ExchangeRetargetStep::NoParent) {
            continue;
        }

        const ObjectHandle owner = objects[next++];
        if (steps_[index].kind != ExchangeRetargetStepKind::Ik) {
            continue;
        }

        Array<ObjectHandle> goals(*allocator_);
        if (auto written =
                writer.WriteList(owner, &IkRetargetStepDefinition::goalSteps, index, steps_, goals);
            !written) {
            return written;
        }
    }

    if (auto set = writer.SetRig(output, &PoseRetarget::sourceRig, sourceRig_); !set) {
        return set;
    }

    if (auto set = writer.SetRig(output, &PoseRetarget::targetRig, targetRig_); !set) {
        return set;
    }

    return writer.With<PoseRetarget>(output, [&](PoseRetarget& retarget) noexcept -> Result<void> {
        retarget.sourcePoses = Move(sourcePoses_);
        retarget.targetPoses = Move(targetPoses_);
        retarget.sourcePose = sourcePose_;
        retarget.targetPose = targetPose_;
        retarget.chainMap = Move(chainMap_);
        retarget.sourceScale = sourceScale_;
        retarget.curves = Move(curves_);
        retarget.profiles = Move(profiles_);
        retarget.gameValues = Move(gameValues_);
#if ROCKS_WITH_EDITOR_DATA
        retarget.preview = preview_;
        auto source = retarget.sourcePreviewMesh.TryAssign(sourcePreviewMesh_, StringView());
        return source ? retarget.targetPreviewMesh.TryAssign(targetPreviewMesh_, StringView())
                      : Move(source);
#else
        return Result<void>::Success();
#endif
    });
}

} // namespace rocks
