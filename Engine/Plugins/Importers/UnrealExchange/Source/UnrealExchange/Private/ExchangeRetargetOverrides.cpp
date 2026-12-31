#include "ExchangeRetargetOverrides.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ValueText.h>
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
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetarget/ScaleGoalStepDefinition.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.generated.h>
#include <PoseRetarget/StretchChainStepDefinition.generated.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.generated.h>
#include <PoseRetarget/WeaponGoalStepDefinition.generated.h>

// UE의 프로필과 오버라이드 → RetargetProfile의 줄이다(Docs/Design/UnrealExchange 26.5절).

namespace rocks::exchange_detail {

namespace exchange_retarget_overrides {

inline constexpr LogCategory LogUnrealExchangeRetarget{"UnrealExchangeRetarget"};

using Kind = ExchangeField::Kind;
constexpr usize NotFound = NumericLimits<usize>::Max();
// 가장 긴 경로와 double 하나의 글자가 들어가는 크기다.
constexpr usize PathBytes = 96;
constexpr usize ValueBytes = 40;
constexpr StringView EnabledField = "isEnabled";

// 이 step이 매 프레임 바꿔도 되는 칸이다.
RetargetDrivenFieldList DrivenFields(ExchangeRetargetOpKind kind, Allocator& allocator) noexcept {
    using Op = ExchangeRetargetOpKind;
    switch (kind) {
    case Op::Pelvis:
        return PelvisRetargetStepDefinition(allocator).DrivenFields();
    case Op::Chain:
        return ChainRetargetStepDefinition(allocator).DrivenFields();
    case Op::Ik:
        return IkRetargetStepDefinition(allocator).DrivenFields();
    case Op::StretchChain:
        return StretchChainStepDefinition(allocator).DrivenFields();
    case Op::AlignPole:
        return AlignPoleStepDefinition(allocator).DrivenFields();
    case Op::PinBone:
        return PinBoneStepDefinition(allocator).DrivenFields();
    case Op::CopySourcePose:
        return CopySourcePoseStepDefinition(allocator).DrivenFields();
    case Op::FilterBone:
        return FilterBoneStepDefinition(allocator).DrivenFields();
    case Op::AdditivePose:
        return AdditivePoseStepDefinition(allocator).DrivenFields();
    case Op::RootMotion:
        return RootMotionStepDefinition(allocator).DrivenFields();
    case Op::ChainGoal:
        return ChainGoalStepDefinition(allocator).DrivenFields();
    case Op::BlendToSourceGoal:
        return BlendToSourceGoalStepDefinition(allocator).DrivenFields();
    case Op::OffsetGoal:
        return OffsetGoalStepDefinition(allocator).DrivenFields();
    case Op::ScaleGoal:
        return ScaleGoalStepDefinition(allocator).DrivenFields();
    case Op::WeaponGoal:
        return WeaponGoalStepDefinition(allocator).DrivenFields();
    case Op::StrideWarpGoal:
        return StrideWarpGoalStepDefinition(allocator).DrivenFields();
    case Op::SpeedPlantGoal:
        return SpeedPlantGoalStepDefinition(allocator).DrivenFields();
    case Op::FloorGoal:
        return FloorGoalStepDefinition(allocator).DrivenFields();
    case Op::SourceScale:
    case Op::Curves:
    case Op::PoseChoice:
        break;
    }

    return {};
}

bool Contains(Span<const StringView> items, StringView text) noexcept {
    for (const StringView item : items) {
        if (item == text) {
            return true;
        }
    }

    return false;
}

template <class T>
const T& ValueOf(const ExchangeField& field) noexcept {
    return *static_cast<const T*>(field.Value());
}

bool IsSameRotation(const Quatd& a, const Quatd& b) noexcept {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

// 묶음이 아닌 두 칸의 값이 같으면 참이다.
bool HasSameValue(const ExchangeField& a, const ExchangeField& b) noexcept {
    switch (a.ValueKind()) {
    case Kind::Bool:
    case Kind::InvertedBool:
        return ValueOf<bool>(a) == ValueOf<bool>(b);
    case Kind::Int32:
        return ValueOf<int32>(a) == ValueOf<int32>(b);
    case Kind::Float:
        return ValueOf<float>(a) == ValueOf<float>(b);
    case Kind::Name:
    case Kind::Bone:
        return ValueOf<Name>(a) == ValueOf<Name>(b);
    case Kind::Vector:
        return ValueOf<Vec3>(a) == ValueOf<Vec3>(b);
    case Kind::Rotator:
    case Kind::Quaternion:
        return IsSameRotation(ValueOf<Quatd>(a), ValueOf<Quatd>(b));
    case Kind::Enum:
        return ValueOf<uint8>(a) == ValueOf<uint8>(b);
    case Kind::Ignored:
    case Kind::UnitScale:
    case Kind::Group:
        break;
    }

    return true;
}

// 묶음 안까지 before의 값을 after에 쓴다. 두 목록은 같은 함수가 만든 것이다.
void CopyFields(Span<const ExchangeField> before, Span<const ExchangeField> after) noexcept {
    for (usize index = 0; index < after.Size(); ++index) {
        const ExchangeField& from = before[index];
        void* to = const_cast<void*>(after[index].Value());
        switch (from.ValueKind()) {
        case Kind::Bool:
        case Kind::InvertedBool:
            *static_cast<bool*>(to) = ValueOf<bool>(from);
            break;
        case Kind::Int32:
            *static_cast<int32*>(to) = ValueOf<int32>(from);
            break;
        case Kind::Float:
            *static_cast<float*>(to) = ValueOf<float>(from);
            break;
        case Kind::Name:
        case Kind::Bone:
            *static_cast<Name*>(to) = ValueOf<Name>(from);
            break;
        case Kind::Vector:
            *static_cast<Vec3*>(to) = ValueOf<Vec3>(from);
            break;
        case Kind::Rotator:
        case Kind::Quaternion:
            *static_cast<Quatd*>(to) = ValueOf<Quatd>(from);
            break;
        case Kind::Enum:
            *static_cast<uint8*>(to) = ValueOf<uint8>(from);
            break;
        case Kind::Group:
            CopyFields(from.Fields(), after[index].Fields());
            break;
        case Kind::Ignored:
        case Kind::UnitScale:
            break;
        }
    }
}

} // namespace exchange_retarget_overrides

bool ExchangeRetargetOverrideWriter::TakesInUnreal(
    const ExchangeField& field, const ExchangeRetargetBinding& binding) noexcept {
    using namespace exchange_retarget_overrides;
    const Kind kind = field.ValueKind() == Kind::InvertedBool ? Kind::Bool : field.ValueKind();
    if (binding.curve != Name{}) {
        return kind == Kind::Bool || kind == Kind::Int32 || kind == Kind::Float;
    }

    return binding.variable != nullptr && kind == binding.variable->type;
}

// 쓸 줄의 자리와 이음이다.
struct ExchangeRetargetOverrideWriter::Line {
    Name step;
    Name chain;
    StringView path;
    Name curve;
    Name gameValue;
};

Result<void> ExchangeRetargetOverrideWriter::Warn(usize op, StringView key,
                                                  StringView reason) noexcept {
    using namespace exchange_retarget_overrides;
    auto name = context_.names.Acquire(ops_[op].step.name);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    Log::Warning(LogUnrealExchangeRetarget,
                 "Unreal retargeter {Asset}: a profile changes {Key} of the op {Op}, but {Reason}",
                 asset_, key, name.Value().View(), reason);
    return context_.Warn(AssetDiagnosticCode::UnsupportedSetting, detail_, key);
}

Result<void> ExchangeRetargetOverrideWriter::Append(const Line& line, StringView suffix,
                                                    StringView value,
                                                    RetargetProfile& profile) noexcept {
    RetargetOverride change(context_.allocator);
    change.step = line.step;
    change.chain = line.chain;
    change.curve = line.curve;
    change.gameValue = line.gameValue;
    if (auto made = change.field.TryAssign(line.path); !made) {
        return made;
    }

    if (auto made = change.field.TryAppend(suffix); !made) {
        return made;
    }

    if (auto made = change.value.TryAssign(value); !made) {
        return made;
    }

    return profile.overrides.TryPushBack(Move(change));
}

Result<void> ExchangeRetargetOverrideWriter::AddValue(const Line& line, const ExchangeField& field,
                                                      RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    StringBuilder<ValueBytes> text(context_.allocator);
    switch (field.ValueKind()) {
    case Kind::Bool:
    case Kind::InvertedBool:
        return Append(line, "", ValueOf<bool>(field) ? StringView("true") : StringView("false"),
                      profile);
    case Kind::Int32:
        text.AppendFormat("{}", ValueOf<int32>(field));
        break;
    case Kind::Float:
        text.AppendFormat("{}", ValueOf<float>(field));
        break;
    case Kind::Name:
    case Kind::Bone: {
        auto name = context_.names.Acquire(ValueOf<Name>(field));
        return name ? Append(line, "", name.Value().View(), profile)
                    : Result<void>::Failure(name.Error());
    }
    case Kind::Enum: {
        auto lease = context_.registry.Types().AcquireValueType(field.EnumType(), TypeKind::Enum);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const EnumeratorSchema* found =
            detail::FindEnumeratorByValue(lease.Value().Enum(), ValueOf<uint8>(field));
        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Span<const char> name = EffectiveToolName(*found);
        return Append(line, "", StringView(name.Data(), name.Size()), profile);
    }
    case Kind::Vector: {
        const Vec3& value = ValueOf<Vec3>(field);
        const struct {
            StringView suffix;
            float value;
        } parts[] = {{".x", value.x}, {".y", value.y}, {".z", value.z}};
        for (const auto& part : parts) {
            text.Clear();
            text.AppendFormat("{}", part.value);
            if (auto made = text.Status(); !made) {
                return made;
            }

            if (auto added = Append(line, part.suffix, text.View(), profile); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }
    case Kind::Rotator:
    case Kind::Quaternion: {
        const Quatd& value = ValueOf<Quatd>(field);
        const struct {
            StringView suffix;
            double value;
        } parts[] = {{".x", value.x}, {".y", value.y}, {".z", value.z}, {".w", value.w}};
        for (const auto& part : parts) {
            text.Clear();
            text.AppendFormat("{}", part.value);
            if (auto made = text.Status(); !made) {
                return made;
            }

            if (auto added = Append(line, part.suffix, text.View(), profile); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }
    case Kind::Ignored:
    case Kind::UnitScale:
    case Kind::Group:
        return Result<void>::Success();
    }

    if (auto made = text.Status(); !made) {
        return made;
    }

    return Append(line, "", text.View(), profile);
}

Result<void> ExchangeRetargetOverrideWriter::Add(usize op, const ExchangeRetargetPlace& place,
                                                 const ExchangeField& field, bool hasValue,
                                                 const ExchangeRetargetBinding& binding,
                                                 RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    using Area = ExchangeRetargetPlace::Area;
    if (field.ValueKind() == Kind::Group) {
        for (const ExchangeField& part : field.Fields()) {
            if (auto added = Add(op, place, part, hasValue, {}, profile); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    if (field.ValueKind() == Kind::Ignored || field.ValueKind() == Kind::UnitScale) {
        return Result<void>::Success();
    }

    const ExchangeRetargetOp& base = ops_[op];
    const ExchangeRetargetOp& changed = states_[op];
    const bool isStep = static_cast<usize>(base.kind) < ExchangeRetargetStepKindCount;
    // UE도 에셋의 값이 되는 op에서는 LOD를 보지 않는다.
    if (!isStep && place.area == Area::Shared && field.Path() != RetargetEnabledPath) {
        return Result<void>::Success();
    }

    if (!isStep || field.Path().IsEmpty()) {
        return Warn(op, field.Key(), "Rocks profiles cannot change it; it is not imported");
    }

    if (field.Path().StartsWith("*")) {
        return AddDerived(op, place, field, hasValue, binding, profile);
    }

    // rig의 세기로 푸는 줄이면 UE도 이 두 칸을 읽지 않는다.
    if (base.kind == ExchangeRetargetOpKind::Ik && place.area == Area::Row &&
        changed.goalAlphas[place.row].UsesRig() &&
        (field.Value() == &changed.goalAlphas[place.row].position ||
         field.Value() == &changed.goalAlphas[place.row].rotation)) {
        return Result<void>::Success();
    }

    Line line;
    line.step = base.step.name;
    StringBuilder<PathBytes> path(context_.allocator);
    const bool isChainRow = place.area == Area::Row && base.HasChainRows();
    if (isChainRow) {
        line.chain = changed.RowChain(place.row);
    } else if (place.area == Area::Row) {
        if (auto made = base.AppendRowPath(place.target, path); !made) {
            return made;
        }
    } else if (place.area == Area::Toe) {
        path.AppendFormat("settings.toes[{}].", place.target);
    } else if (place.area == Area::Settings) {
        path.Append("settings.");
    }

    // 줄이 이름 하나면 줄 자신이 칸이다.
    if (field.Path() != ".") {
        path.Append(field.Path());
    }

    if (auto made = path.Status(); !made) {
        return made;
    }

    line.path = path.View();
    if (!binding.IsSet()) {
        return hasValue ? AddValue(line, field, profile) : Result<void>::Success();
    }

    const RetargetDrivenFieldList driven = DrivenFields(base.kind, context_.allocator);
    const bool canDrive =
        line.path == EnabledField || Contains(isChainRow ? driven.row : driven.step, line.path);
    // 곱하는 칸은 커브와 변수의 단위와 다르다.
    if (!canDrive || field.Factor() != 1.0) {
        if (auto warned = Warn(op, field.Key(),
                               "it cannot follow this curve or variable; the "
                               "stored value is used");
            !warned) {
            return warned;
        }

        return hasValue ? AddValue(line, field, profile) : Result<void>::Success();
    }

    // 벡터와 회전은 성분마다의 값을 먼저 적고 칸 전체를 잇는다.
    const bool isWhole = field.ValueKind() == Kind::Vector || field.ValueKind() == Kind::Rotator ||
                         field.ValueKind() == Kind::Quaternion;
    if (isWhole && hasValue) {
        if (auto added = AddValue(line, field, profile); !added) {
            return added;
        }
    }

    line.curve = binding.curve;
    line.gameValue = binding.variable != nullptr ? binding.variable->name : Name{};
    return isWhole || !hasValue ? Append(line, "", "", profile) : AddValue(line, field, profile);
}

Result<void> ExchangeRetargetOverrideWriter::AddFlag(const Line& line, bool value,
                                                     bool isOnlySource, StringView key, usize op,
                                                     const ExchangeRetargetBinding& binding,
                                                     RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    Line flag = line;
    if (binding.IsSet()) {
        if (isOnlySource) {
            flag.curve = binding.curve;
            flag.gameValue = binding.curve == Name{} ? binding.variable->name : Name{};
        } else if (auto warned = Warn(op, key,
                                      "it cannot follow this curve or variable; the "
                                      "stored value is used");
                   !warned) {
            return warned;
        }
    }

    return Append(flag, "", value ? StringView("true") : StringView("false"), profile);
}

bool ExchangeRetargetOverrideWriter::IsIkEnabled(Span<const ExchangeRetargetOp> states, usize ik,
                                                 Name chain, usize skipped) const noexcept {
    using namespace exchange_retarget_overrides;
    const usize ikRow = states[ik].FindRow(chain);
    if (ik != skipped && ikRow != NotFound && !states[ik].ikEnabled[ikRow]) {
        return false;
    }

    // 끈 목표 op은 아무것도 끄지 못한다.
    for (usize index = 0; index < ops_.Size(); ++index) {
        const ExchangeRetargetOp& goals = states[index];
        if (index == skipped || ops_[index].isDropped || ops_[index].step.parent != ik ||
            goals.kind != ExchangeRetargetOpKind::ChainGoal || !goals.isUeEnabled) {
            continue;
        }

        const usize row = goals.FindRow(chain);
        if (row != NotFound && !goals.goalsEnabled[row]) {
            return false;
        }
    }

    return true;
}

Result<void> ExchangeRetargetOverrideWriter::AddIkEnabled(usize op, usize row, StringView key,
                                                          const ExchangeRetargetBinding& binding,
                                                          RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    const ExchangeRetargetOp& changed = states_[op];
    const bool isIk = changed.kind == ExchangeRetargetOpKind::Ik;
    if (!isIk && !changed.isUeEnabled) {
        return Result<void>::Success();
    }

    const usize ik = isIk ? op : ops_[op].step.parent;
    Line line;
    line.step = ops_[ik].step.name;
    line.chain = changed.RowChain(row);
    line.path = EnabledField;
    if (ops_[ik].FindRow(line.chain) == NotFound) {
        return Warn(op, key, "the IK op has no settings for the chain; it is not imported");
    }

    // 이 op이 정하는 것과 나머지가 정하는 것을 나눈다. 모두 참이어야 켜진다.
    const bool own = isIk ? changed.ikEnabled[row] : changed.goalsEnabled[row];
    const bool others = IsIkEnabled(states_, ik, line.chain, op);
    return AddFlag(line, own && others, others, key, op, binding, profile);
}

Result<void> ExchangeRetargetOverrideWriter::AddGoalSwitches(usize op,
                                                             RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    const usize ik = ops_[op].step.parent;
    for (usize row = 0; row < states_[op].goalsEnabled.Size(); ++row) {
        if (states_[op].goalsEnabled[row]) {
            continue;
        }

        const Name chain = states_[op].RowChain(row);
        const bool isEnabled = IsIkEnabled(states_, ik, chain, NotFound);
        Line line;
        line.step = ops_[ik].step.name;
        line.chain = chain;
        line.path = EnabledField;
        auto added = ops_[ik].FindRow(chain) == NotFound
                         ? Warn(op, "EnableIK",
                                "the IK op has no settings for the chain; it is not imported")
                         : Append(line, "", isEnabled ? "true" : "false", profile);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRetargetOverrideWriter::AddIkDifferences(usize op,
                                                              RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    if (ops_[op].isBlocked) {
        return Result<void>::Success();
    }

    for (usize row = 0; row < ops_[op].RowCount(); ++row) {
        Line line;
        line.step = ops_[op].step.name;
        line.chain = ops_[op].RowChain(row);
        line.path = EnabledField;
        const bool isEnabled = IsIkEnabled(states_, op, line.chain, NotFound);
        if (isEnabled == IsIkEnabled(ops_, op, line.chain, NotFound)) {
            continue;
        }

        if (auto added = Append(line, "", isEnabled ? "true" : "false", profile); !added) {
            return added;
        }
    }

    // IK op에 줄이 없는 사슬은 기본값으로 풀린다. 켜진 것을 끌 자리가 없다.
    for (usize index = 0; index < ops_.Size(); ++index) {
        const ExchangeRetargetOp& goals = states_[index];
        const bool isMine = !ops_[index].isDropped && ops_[index].step.parent == op &&
                            goals.kind == ExchangeRetargetOpKind::ChainGoal && goals.isUeEnabled;
        for (usize row = 0; isMine && row < goals.goalsEnabled.Size(); ++row) {
            if (goals.goalsEnabled[row] || ops_[op].FindRow(goals.RowChain(row)) != NotFound) {
                continue;
            }

            if (auto warned = Warn(index, "EnableIK",
                                   "the IK op has no settings for the chain; it is not imported");
                !warned) {
                return warned;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRetargetOverrideWriter::AddNumber(const Line& line, float value,
                                                       RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    StringBuilder<ValueBytes> text(context_.allocator);
    if (auto made = text.TryAppendFormat("{}", value); !made) {
        return made;
    }

    return Append(line, "", text.View(), profile);
}

Result<void> ExchangeRetargetOverrideWriter::AddGoalAlpha(usize op, usize row, StringView key,
                                                          const ExchangeRetargetBinding& binding,
                                                          RetargetProfile& profile) noexcept {
    const ExchangeRetargetGoalAlpha& alpha = states_[op].goalAlphas[row];
    Line line;
    line.step = ops_[op].step.name;
    line.chain = states_[op].RowChain(row);
    line.path = "overridesGoalAlpha";
    const bool hasRig = alpha.HasRigAlpha();
    if (auto added =
            AddFlag(line, alpha.isOverridden || hasRig, !hasRig, key, op, binding, profile);
        !added || !hasRig) {
        return added;
    }

    // 덮는지에 따라 rig의 세기와 op의 세기가 바뀐다.
    line.path = "goalPositionAlpha";
    if (auto added = AddNumber(line, alpha.Position(), profile); !added) {
        return added;
    }

    line.path = "goalRotationAlpha";
    return AddNumber(line, alpha.Rotation(), profile);
}

Result<void> ExchangeRetargetOverrideWriter::AddDerived(usize op,
                                                        const ExchangeRetargetPlace& place,
                                                        const ExchangeField& field, bool hasValue,
                                                        const ExchangeRetargetBinding& binding,
                                                        RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    if (!hasValue) {
        return Warn(op, field.Key(), "its value cannot be read; it is not imported");
    }

    const ExchangeRetargetOp& base = ops_[op];
    const ExchangeRetargetOp& changed = states_[op];
    Line line;
    line.step = base.step.name;
    line.path = EnabledField;
    if (field.Path() == RetargetEnabledPath) {
        if (base.isBlocked) {
            return Warn(op, field.Key(), "the op has no IK rig; it is not imported");
        }

        const bool isMain = field.Value() == &changed.isUeEnabled;
        return AddFlag(line, changed.isUeEnabled && changed.copiesBasePose,
                       isMain ? changed.copiesBasePose : changed.isUeEnabled, field.Key(), op,
                       binding, profile);
    }

    if (field.Path() == RetargetIkEnabledPath) {
        return AddIkEnabled(op, place.row, field.Key(), binding, profile);
    }

    if (field.Path() == RetargetGoalAlphaPath) {
        return AddGoalAlpha(op, place.row, field.Key(), binding, profile);
    }

    const ExchangeRetargetFloorUse& uses = changed.floorUses[place.row];
    line.chain = changed.RowChain(place.row);
    const bool isAlpha = field.Path() == RetargetToeAlphaPath;
    if (!isAlpha) {
        const bool isFoot = field.Value() == &uses.usesFoot;
        line.path = "usesFoot";
        // 발가락을 켜고 끄면 발가락의 세기도 바뀌므로 하나에만 이을 수 없다.
        if (auto added = AddFlag(line, uses.usesFoot || uses.usesToes, isFoot && !uses.usesToes,
                                 field.Key(), op, binding, profile);
            !added || isFoot) {
            return added;
        }
    }

    line.path = "toeAlpha";
    if (isAlpha && binding.IsSet()) {
        if (uses.usesToes) {
            line.curve = binding.curve;
            line.gameValue = binding.curve == Name{} ? binding.variable->name : Name{};
        } else if (auto warned = Warn(op, field.Key(),
                                      "it cannot follow this curve or variable; "
                                      "the stored value is used");
                   !warned) {
            return warned;
        }
    }

    return AddNumber(line, uses.usesToes ? uses.toeAlpha : 0.0f, profile);
}

Result<void> ExchangeRetargetOverrideWriter::CompareFields(usize op,
                                                           const ExchangeRetargetPlace& place,
                                                           Span<const ExchangeField> before,
                                                           Span<const ExchangeField> after,
                                                           RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    for (usize index = 0; index < after.Size(); ++index) {
        const ExchangeField& field = after[index];
        if (field.ValueKind() == Kind::Group) {
            if (auto compared =
                    CompareFields(op, place, before[index].Fields(), field.Fields(), profile);
                !compared) {
                return compared;
            }

            continue;
        }

        if (field.Path() == RetargetIkEnabledPath || HasSameValue(before[index], field)) {
            continue;
        }

        if (auto added = Add(op, place, field, true, {}, profile); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRetargetOverrideWriter::CompareRow(usize op, usize baseRow, usize row,
                                                        RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    using Fields = Span<const ExchangeField>;
    using Area = ExchangeRetargetPlace::Area;
    ExchangeRetargetOp& base = ops_[op];
    ExchangeRetargetOp& changed = states_[op];
    // 프로필의 설정에는 rig의 세기가 없다.
    if (changed.kind == ExchangeRetargetOpKind::Ik) {
        changed.goalAlphas[row].rigPosition = base.goalAlphas[baseRow].rigPosition;
        changed.goalAlphas[row].rigRotation = base.goalAlphas[baseRow].rigRotation;
    }

    auto compared = VisitRetargetRowFields(base, baseRow, [&](Fields before) noexcept {
        return VisitRetargetRowFields(changed, row, [&](Fields after) noexcept {
            return CompareFields(op, {Area::Row, row, baseRow}, before, after, profile);
        });
    });
    // UE의 목표 op에 줄이 없는 것이다(AddStoppedRows). UE의 칸으로는 적을 수 없다.
    if (compared && changed.kind == ExchangeRetargetOpKind::ChainGoal &&
        !changed.step.chainGoal.chains[row].isEnabled) {
        Line line;
        line.step = base.step.name;
        line.chain = base.RowChain(baseRow);
        line.path = EnabledField;
        return Append(line, "", "false", profile);
    }

    if (!compared || changed.kind != ExchangeRetargetOpKind::FloorGoal) {
        return compared;
    }

    const ExchangeRetargetFloorUse& baseToes = base.floorUses[baseRow];
    const ExchangeRetargetFloorUse& toes = changed.floorUses[row];
    if (baseToes.toeCount != toes.toeCount) {
        return Warn(op, "AllToes", "it changes the number of toes; the toes are not imported");
    }

    for (usize index = 0; index < toes.toeCount; ++index) {
        const usize baseToe = baseToes.firstToe + index;
        const usize toe = toes.firstToe + index;
        compared = VisitRetargetToeFields(base, baseToe, [&](Fields before) noexcept {
            return VisitRetargetToeFields(changed, toe, [&](Fields after) noexcept {
                return CompareFields(op, {Area::Toe, toe, baseToe}, before, after, profile);
            });
        });
        if (!compared) {
            return compared;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRetargetOverrideWriter::CopySettings(usize op,
                                                          ExchangeRetargetOp& changed) noexcept {
    using namespace exchange_retarget_overrides;
    using Fields = Span<const ExchangeField>;
    const auto copy = [](Fields before, Fields after) noexcept {
        CopyFields(before, after);
        return Result<void>::Success();
    };
    ExchangeRetargetOp& base = ops_[op];
    if (auto copied = VisitRetargetSharedFields(base,
                                                [&](Fields before) noexcept {
                                                    return VisitRetargetSharedFields(
                                                        changed, [&](Fields after) noexcept {
                                                            return copy(before, after);
                                                        });
                                                });
        !copied) {
        return copied;
    }

    return VisitRetargetSettingsFields(base, [&](Fields before) noexcept {
        return VisitRetargetSettingsFields(
            changed, [&](Fields after) noexcept { return copy(before, after); });
    });
}

Result<void> ExchangeRetargetOverrideWriter::AddDifferences(usize op,
                                                            RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_overrides;
    using Fields = Span<const ExchangeField>;
    using Area = ExchangeRetargetPlace::Area;
    ExchangeRetargetOp& base = ops_[op];
    ExchangeRetargetOp& changed = states_[op];
    auto compared = VisitRetargetSharedFields(base, [&](Fields before) noexcept {
        return VisitRetargetSharedFields(changed, [&](Fields after) noexcept {
            return CompareFields(op, {Area::Shared}, before, after, profile);
        });
    });
    if (!compared) {
        return compared;
    }

    compared = VisitRetargetSettingsFields(base, [&](Fields before) noexcept {
        return VisitRetargetSettingsFields(changed, [&](Fields after) noexcept {
            return CompareFields(op, {Area::Settings}, before, after, profile);
        });
    });
    if (!compared) {
        return compared;
    }

    const StringView rowsKey = ExchangeRetargetOpTypes[static_cast<usize>(base.kind)].rows;
    const bool hasChains = base.HasChainRows();
    if (!hasChains && base.RowCount() != changed.RowCount()) {
        return Warn(op, rowsKey, "the number of entries differs; the list is not imported");
    }

    for (usize row = 0; row < changed.RowCount(); ++row) {
        const usize baseRow = hasChains ? base.FindRow(changed.RowChain(row)) : row;
        auto done = baseRow == NotFound ? Warn(op, rowsKey,
                                               "it adds a chain the op does not have; the chain is "
                                               "not imported")
                                        : CompareRow(op, baseRow, row, profile);
        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
