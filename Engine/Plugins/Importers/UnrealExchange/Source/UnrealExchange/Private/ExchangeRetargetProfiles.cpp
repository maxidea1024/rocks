#include "ExchangeRetargetProfiles.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>

// UE의 프로필과 오버라이드 묶음을 읽는다(Docs/Design/UnrealExchange 26.5절).

namespace rocks::exchange_detail {

namespace exchange_retarget_profiles {

inline constexpr LogCategory LogUnrealExchangeProfiles{"UnrealExchangeProfiles"};

using Row = ExchangePoseRetargetRow;
using Area = ExchangeRetargetPlace::Area;
using OpKind = ExchangeRetargetOpKind;
constexpr usize NotFound = NumericLimits<usize>::Max();
constexpr usize PlaceBytes = 64;

// UE의 경로 한 마디다. 목록이 아니면 index가 음수다.
struct PathStep {
    StringView name;
    int32 index = -1;
};

// 경로가 가리키는 칸을 찾아 use(field, place)를 부른다. 없는 칸이면 found가 거짓이다.
template <class Function>
Result<void> FindField(Span<const ExchangeField> fields, Span<const PathStep> path,
                       const ExchangeRetargetPlace& place, bool& found, Function&& use) noexcept {
    found = false;
    const ExchangeField* field =
        path.IsEmpty() ? nullptr : ExchangeField::Find(fields, path[0].name);
    if (field == nullptr || path[0].index >= 0) {
        return Result<void>::Success();
    }

    const Span<const PathStep> rest = path.Slice(1, path.Size() - 1);
    if (rest.IsEmpty()) {
        found = true;
        return use(*field, place);
    }

    if (field->ValueKind() == ExchangeField::Kind::Group) {
        return FindField(field->Fields(), rest, place, found, use);
    }

    if (field->ValueKind() == ExchangeField::Kind::Bone && rest.Size() == 1 &&
        rest[0].name == "BoneName") {
        found = true;
        return use(field->BoneName(), place);
    }

    return Result<void>::Success();
}

// op의 목록 안의 칸을 찾는다. path[0]은 줄이다.
template <class Function>
Result<void> FindRowField(ExchangeRetargetOp& op, Span<const PathStep> path, bool& found,
                          Function&& use) noexcept {
    using Fields = Span<const ExchangeField>;
    found = false;
    const usize row = path[0].index < 0 ? NotFound : static_cast<usize>(path[0].index);
    if (row >= op.RowCount()) {
        return Result<void>::Success();
    }

    const Span<const PathStep> rest = path.Slice(1, path.Size() - 1);
    const bool isToe = op.kind == OpKind::FloorGoal && rest.Size() > 1 && rest[0].name == "Toes" &&
                       rest[1].name == "AllToes";
    if (!isToe) {
        return VisitRetargetRowFields(op, row, [&](Fields fields) noexcept {
            return FindField(fields, rest, {Area::Row, row, row}, found, use);
        });
    }

    const ExchangeRetargetFloorUse& toes = op.floorUses[row];
    if (rest[1].index < 0 || static_cast<usize>(rest[1].index) >= toes.toeCount) {
        return Result<void>::Success();
    }

    const usize toe = toes.firstToe + static_cast<usize>(rest[1].index);
    return VisitRetargetToeFields(op, toe, [&](Fields fields) noexcept {
        return FindField(fields, rest.Slice(2, rest.Size() - 2), {Area::Toe, toe, toe}, found, use);
    });
}

// UE의 경로가 가리키는 칸을 op에서 찾는다.
template <class Function>
Result<void> FindOpField(ExchangeRetargetOp& op, Span<const PathStep> path, bool& found,
                         Function&& use) noexcept {
    using Fields = Span<const ExchangeField>;
    found = false;
    if (path.IsEmpty()) {
        return Result<void>::Success();
    }

    const StringView rows = ExchangeRetargetOpTypes[static_cast<usize>(op.kind)].rows;
    if (!rows.IsEmpty() && path[0].name == rows) {
        return FindRowField(op, path, found, use);
    }

    auto done = VisitRetargetSettingsFields(op, [&](Fields fields) noexcept {
        return FindField(fields, path, {Area::Settings}, found, use);
    });
    if (!done || found) {
        return done;
    }

    return VisitRetargetSharedFields(op, [&](Fields fields) noexcept {
        return FindField(fields, path, {Area::Shared}, found, use);
    });
}

} // namespace exchange_retarget_profiles

// 프로필의 항목 하나다. 이름이 없으면 같은 종류의 op 모두를 바꾼다.
struct ExchangeRetargetProfileReader::OpProfile {
    Name op;
    StringView type;
    JsonValue settings;
    bool isUsed = false;
};

struct ExchangeRetargetProfileReader::OverrideSet {
    explicit OverrideSet(Allocator& allocator) noexcept : states(allocator) {
    }

    JsonValue ops;
    // 이 묶음까지 켰을 때의 op이다. 읽은 뒤에만 있다.
    Array<ExchangeRetargetOp> states;
    bool isRead = false;
};

ExchangeRetargetOverrideWriter
ExchangeRetargetProfileReader::MakeWriter(ExchangePoseRetargetRow row,
                                          Array<ExchangeRetargetOp>& states) noexcept {
    return ExchangeRetargetOverrideWriter(context_, base_.asset, base_.ops, states.View(),
                                          static_cast<uint64>(row));
}

ExchangeFieldReader ExchangeRetargetProfileReader::MakeReader(ExchangePoseRetargetRow row,
                                                              StringView place) noexcept {
    return ExchangeFieldReader(context_, base_.asset, static_cast<uint64>(row), place);
}

Result<void> ExchangeRetargetProfileReader::WarnUnusedItem(ExchangePoseRetargetRow row,
                                                           StringView place,
                                                           StringView op) noexcept {
    using namespace exchange_retarget_profiles;
    Log::Warning(
        LogUnrealExchangeProfiles,
        "Unreal retargeter {Asset}: {Place} changes {Op}, but no imported op takes it (the "
        "op is missing or of another type, or a later entry replaces this one); the "
        "change is dropped",
        base_.asset, place, op);
    return context_.Warn(AssetDiagnosticCode::UnsupportedSetting, static_cast<uint64>(row), op);
}

usize ExchangeRetargetProfileReader::FindOp(Name name) const noexcept {
    using namespace exchange_retarget_profiles;
    for (usize index = 0; index < base_.ops.Size(); ++index) {
        if (base_.ops[index].step.name == name && !base_.ops[index].isDropped) {
            return index;
        }
    }

    return NotFound;
}

Result<void> ExchangeRetargetProfileReader::CopyStates(Span<const ExchangeRetargetOp> from,
                                                       Array<ExchangeRetargetOp>& out) noexcept {
    for (const ExchangeRetargetOp& op : from) {
        ExchangeRetargetOp state(context_.allocator);
        if (auto copied = state.CopyLayout(op); !copied) {
            return copied;
        }

        if (auto pushed = out.TryPushBack(Move(state)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

ExchangeRetargetPoseNames
ExchangeRetargetProfileReader::ChosenPoses(Span<const ExchangeRetargetOp> states,
                                           const ExchangeRetargetPoseNames& plain) const noexcept {
    // UE는 첫 pose op만 보고, 켜졌는지는 보지 않는다. 둘째부터는 뺀 op이다.
    for (usize index = 0; index < states.Size(); ++index) {
        const ExchangeRetargetOp& op = states[index];
        if (op.kind != ExchangeRetargetOpKind::PoseChoice || base_.ops[index].isDropped) {
            continue;
        }

        ExchangeRetargetPoseNames chosen = plain;
        if (op.overridesSourcePose && op.sourcePose != Name{}) {
            chosen.source = op.sourcePose;
        }

        if (op.overridesTargetPose && op.targetPose != Name{}) {
            chosen.target = op.targetPose;
        }

        return chosen;
    }

    return plain;
}

Result<void> ExchangeRetargetProfileReader::ApplyChainMap(usize op, JsonValue settings,
                                                          StringView place,
                                                          ExchangeRetargetOp& state) noexcept {
    using namespace exchange_retarget_profiles;
    const JsonValue mapping = Member(settings, "ChainMapping");
    if (state.kind != OpKind::Chain || !mapping.IsValid()) {
        return Result<void>::Success();
    }

    ExchangeFieldReader reader = MakeReader(Row::Profiles, place);
    if (auto read = ReadRetargetChainMap(mapping, reader, state); !read) {
        return read;
    }

    // 짝이 없는 사슬은 UE가 옮기지 않는다. 다른 원본 사슬로 바꾸는 것은 Rocks의 프로필이 하지
    // 못한다.
    bool isOther = false;
    for (RetargetChainSettings& row : state.step.chain.chains) {
        const Name before = FindRetargetSourceChain(base_.ops[op].chainMap.View(), row.chain);
        const Name after = FindRetargetSourceChain(state.chainMap.View(), row.chain);
        row.isEnabled = row.isEnabled && (before == Name{} || after != Name{});
        isOther = isOther || (before != Name{} && after != Name{} && before != after);
    }

    Array<ExchangeRetargetOp> none(context_.allocator);
    return isOther ? MakeWriter(Row::Profiles, none)
                         .Warn(op, "ChainMapping",
                               "Rocks maps the chains once in the asset; the map of the asset is "
                               "used")
                   : Result<void>::Success();
}

Result<void> ExchangeRetargetProfileReader::ApplyRig(usize op, JsonValue settings,
                                                     ExchangeRetargetOp& state) noexcept {
    using namespace exchange_retarget_profiles;
    const JsonValue value = Member(settings, "IKRigAsset");
    if (state.kind != OpKind::Ik || !value.IsValid()) {
        return Result<void>::Success();
    }

    AssetId rig;
    bool isSet = false;
    if (auto read = context_.DumpReference(value, rig, isSet, static_cast<uint64>(Row::Profiles));
        !read) {
        return read;
    }

    // UE의 IK op은 rig가 없으면 돌지 않는다.
    state.isUeEnabled = state.isUeEnabled && isSet;
    const ExchangeRetargetOp& base = base_.ops[op];
    const AssetId used = base.step.rig.IsNull() ? base_.targetRig : base.step.rig;
    Array<ExchangeRetargetOp> none(context_.allocator);
    return isSet && !base.isBlocked && rig != used
               ? MakeWriter(Row::Profiles, none)
                     .Warn(op, "IKRigAsset", "a Rocks profile cannot change the IK rig of a step")
               : Result<void>::Success();
}

Result<void> ExchangeRetargetProfileReader::ReadState(usize op, const OpProfile& item,
                                                      StringView place,
                                                      ExchangeRetargetOp& state) noexcept {
    using namespace exchange_retarget_profiles;
    const ExchangeRetargetOp& base = base_.ops[op];
    state.kind = base.kind;
    Array<ExchangeRetargetOp> none(context_.allocator);
    if (auto copied = MakeWriter(Row::Profiles, none).CopySettings(op, state); !copied) {
        return copied;
    }

    ExchangeFieldReader reader = MakeReader(Row::Profiles, place);
    if (auto read = ReadRetargetOpSettings(item.settings, reader, state); !read) {
        return read;
    }

    if (auto added = state.AddStoppedRows(base); !added) {
        return added;
    }

    auto applied = ApplyChainMap(op, item.settings, place, state);
    return applied ? ApplyRig(op, item.settings, state) : Move(applied);
}

Result<void> ExchangeRetargetProfileReader::ReadOpProfiles(JsonValue items, StringView place,
                                                           Array<ExchangeRetargetOp>& states,
                                                           RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_profiles;
    if (auto copied = CopyStates(base_.ops, states); !copied) {
        return copied;
    }

    Array<OpProfile> entries(context_.allocator);
    ExchangeFieldReader list = MakeReader(Row::Profiles, place);
    if (auto read =
            list.ReadList(items, "ops",
                          [&](JsonValue item, usize) noexcept -> Result<void> {
                              OpProfile entry;
                              const ExchangeField fields[] = {
                                  {"op", entry.op},
                                  ExchangeField::Ignored("type"),
                                  ExchangeField::Ignored("settings"),
                              };
                              if (auto done = list.Read(item, fields); !done) {
                                  return done;
                              }

                              entry.settings = Member(item, "settings");
                              return ReadString(Member(item, "type"), entry.type)
                                         ? entries.TryPushBack(entry)
                                         : context_.Corrupt(static_cast<uint64>(Row::Profiles));
                          });
        !read) {
        return read;
    }

    // 항목은 설정 전체를 바꾸므로 op마다 하나만 남는다. UE는 이름이 같은 앞의 항목을 뒤의 것으로
    // 바꾸고(이름이 없는 것끼리도), 이름이 없는 것을 마지막에 쓴다. 종류가 다른 항목은 쓰지 않는다
    // (FRetargetProfile::MergeWithOtherProfile, ApplyOpProfilesToOpStruct).
    StringBuilder<PlaceBytes> at(context_.allocator);
    Array<bool> changes(context_.allocator);
    if (auto sized = changes.TryResize(states.Size()); !sized) {
        return sized;
    }

    for (usize op = 0; op < states.Size(); ++op) {
        const ExchangeRetargetOp& base = base_.ops[op];
        usize named = NotFound;
        usize unnamed = NotFound;
        for (usize index = 0; index < entries.Size(); ++index) {
            usize& last = entries[index].op == Name{} ? unnamed : named;
            if (entries[index].op == Name{} || entries[index].op == base.step.name) {
                last = index;
            }
        }

        const auto fits = [&](usize index) noexcept {
            return index != NotFound &&
                   entries[index].type ==
                       ExchangeRetargetOpTypes[static_cast<usize>(base.kind)].settingsPath;
        };
        const usize chosen = fits(unnamed) ? unnamed : named;
        if (base.isDropped || !fits(chosen)) {
            continue;
        }

        at.Clear();
        ExchangeRetargetOp state(context_.allocator);
        auto made = at.TryAppendFormat("{}.ops[{}]", place, chosen);
        if (auto read = made ? ReadState(op, entries[chosen], at.View(), state) : Move(made);
            !read) {
            return read;
        }

        entries[chosen].isUsed = true;
        states[op] = Move(state);
        changes[op] = true;
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        at.Clear();
        if (auto made = at.TryAppendFormat("{}.ops[{}]", place, index); !made) {
            return made;
        }

        if (auto warned = entries[index].isUsed
                              ? Result<void>::Success()
                              : WarnUnusedItem(Row::Profiles, at.View(), entries[index].type);
            !warned) {
            return warned;
        }
    }

    ExchangeRetargetOverrideWriter writer = MakeWriter(Row::Profiles, states);
    for (usize op = 0; op < states.Size(); ++op) {
        // pose를 고르는 op은 프로필의 pose가 된다.
        if (changes[op] && states[op].kind != OpKind::PoseChoice) {
            if (auto added = writer.AddDifferences(op, profile); !added) {
                return added;
            }
        }

        if (states[op].kind == OpKind::Ik) {
            if (auto added = writer.AddIkDifferences(op, profile); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRetargetProfileReader::ReadProfiles(JsonValue profiles, Name current,
                                                         Array<RetargetProfile>& out) noexcept {
    using namespace exchange_retarget_profiles;
    ExchangeFieldReader list = MakeReader(Row::Profiles, "data");
    return list.ReadList(
        profiles, "profiles", [&](JsonValue item, usize index) noexcept -> Result<void> {
            StringBuilder<PlaceBytes> place(context_.allocator);
            if (auto made = place.TryAppendFormat("profiles[{}]", index); !made) {
                return made;
            }

            RetargetProfile profile(context_.allocator);
            bool setsSource = false;
            bool setsTarget = false;
            ExchangeRetargetPoseNames set;
            const ExchangeField fields[] = {
                {"name", profile.name},
                {"bApplySourceRetargetPose", setsSource},
                {"SourceRetargetPoseName", set.source},
                {"bApplyTargetRetargetPose", setsTarget},
                {"TargetRetargetPoseName", set.target},
                // UE도 프로필을 합칠 때 옮기지 않는다.
                ExchangeField::Ignored("bForceAllIKOff"),
                ExchangeField::Ignored("ops"),
            };
            ExchangeFieldReader reader = MakeReader(Row::Profiles, place.View());
            if (auto read = reader.Read(item, fields); !read) {
                return read;
            }

            profile.isActiveByDefault = current != Name{} && profile.name == current;
            Array<ExchangeRetargetOp> states(context_.allocator);
            if (auto read = ReadOpProfiles(Member(item, "ops"), place.View(), states, profile);
                !read) {
                return read;
            }

            // 프로필이 고른 pose를 pose op이 다시 덮는다. 이름이 비었으면 UE는 에셋의 것을 둔다.
            setsSource = setsSource && set.source != Name{};
            setsTarget = setsTarget && set.target != Name{};
            const ExchangeRetargetPoseNames plain{setsSource ? set.source : base_.poses.source,
                                                  setsTarget ? set.target : base_.poses.target};
            const ExchangeRetargetPoseNames before = ChosenPoses(base_.ops, base_.poses);
            const ExchangeRetargetPoseNames after = ChosenPoses(states.View(), plain);
            profile.changesSourcePose =
                after.source != before.source || (setsSource && after.source == plain.source);
            profile.changesTargetPose =
                after.target != before.target || (setsTarget && after.target == plain.target);
            profile.sourcePose = profile.changesSourcePose ? after.source : Name{};
            profile.targetPose = profile.changesTargetPose ? after.target : Name{};
            return out.TryPushBack(Move(profile));
        });
}

Result<void> ExchangeRetargetProfileReader::ReadChange(usize op, JsonValue item, StringView place,
                                                       Array<ExchangeRetargetOp>& states,
                                                       RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_profiles;
    Name curve;
    Name variableName;
    const ExchangeField fields[] = {
        {"curve", curve},
        {"variable", variableName},
        ExchangeField::Ignored("path"),
        ExchangeField::Ignored("value"),
    };
    ExchangeFieldReader reader = MakeReader(Row::OverrideSets, place);
    if (auto read = reader.Read(item, fields); !read) {
        return read;
    }

    Array<PathStep> path(context_.allocator);
    auto readPath = reader.ReadList(
        Member(item, "path"), "path", [&](JsonValue part, usize) noexcept -> Result<void> {
            PathStep step;
            const ExchangeField partFields[] = {
                ExchangeField::Ignored("name"),
                {"index", step.index},
            };
            if (auto read = reader.Read(part, partFields); !read) {
                return read;
            }

            return ReadString(Member(part, "name"), step.name)
                       ? path.TryPushBack(step)
                       : context_.Corrupt(static_cast<uint64>(Row::OverrideSets));
        });
    if (!readPath) {
        return readPath;
    }

    ExchangeRetargetOverrideWriter writer = MakeWriter(Row::OverrideSets, states);
    // UE처럼 커브가 변수를 이긴다. 없는 변수는 이음이 없는 것과 같다.
    ExchangeRetargetBinding binding;
    binding.curve = curve;
    for (const ExchangeRetargetVariable& variable : base_.variables) {
        if (curve == Name{} && variableName != Name{} && variable.name == variableName) {
            binding.variable = &variable;
        }
    }

    ExchangeRetargetOp& changed = states[op];
    bool found = false;
    auto written = FindOpField(
        changed, path.View(), found,
        [&](const ExchangeField& field,
            const ExchangeRetargetPlace& target) noexcept -> Result<void> {
            if (field.ValueKind() == ExchangeField::Kind::Ignored) {
                return Result<void>::Success();
            }

            if (binding.IsSet() && !ExchangeRetargetOverrideWriter::TakesInUnreal(field, binding)) {
                return writer.Warn(op, field.Key(),
                                   "it follows a curve or a variable of another type, so Unreal "
                                   "does not write it either; it is not imported");
            }

            // 변수의 기본값에서 시작한다.
            const JsonValue value =
                binding.variable != nullptr ? binding.variable->value : Member(item, "value");
            bool hasValue = false;
            if (value.IsValid()) {
                const usize kept = reader.KeptCount();
                if (auto read = reader.ReadField(value, field); !read) {
                    return read;
                }

                hasValue = reader.KeptCount() == kept;
            } else if (auto warned = writer.Warn(op, field.Key(), "its stored value is broken");
                       !warned) {
                return warned;
            }

            // pose를 고르는 op은 이 묶음의 값을 모두 읽은 뒤에 적는다.
            if (changed.kind == OpKind::PoseChoice) {
                return binding.IsSet() ? writer.Warn(op, field.Key(),
                                                     "it cannot follow a curve or a variable; the "
                                                     "stored value is used")
                                       : Result<void>::Success();
            }

            auto added = writer.Add(op, target, field, hasValue, binding, profile);
            return added && changed.kind == OpKind::ChainGoal && field.Path() == RetargetEnabledPath
                       ? writer.AddGoalSwitches(op, profile)
                       : Move(added);
        });
    if (!written || found) {
        return written;
    }

    return writer.Warn(op, path.IsEmpty() ? StringView("path") : path[path.Size() - 1].name,
                       "the op does not have it; it is not imported");
}

Result<void> ExchangeRetargetProfileReader::ReadOpOverrides(JsonValue item, StringView place,
                                                            Array<ExchangeRetargetOp>& states,
                                                            RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_profiles;
    Name name;
    const ExchangeField fields[] = {
        {"op", name},
        ExchangeField::Ignored("changes"),
    };
    ExchangeFieldReader reader = MakeReader(Row::OverrideSets, place);
    if (auto read = reader.Read(item, fields); !read) {
        return read;
    }

    const usize op = FindOp(name);
    if (op == NotFound) {
        StringView text;
        (void)ReadString(Member(item, "op"), text);
        return WarnUnusedItem(Row::OverrideSets, place, text);
    }

    return reader.ReadList(
        Member(item, "changes"), "changes", [&](JsonValue change, usize index) noexcept {
            StringBuilder<PlaceBytes> at(context_.allocator);
            auto made = at.TryAppendFormat("{}.changes[{}]", place, index);
            return made ? ReadChange(op, change, at.View(), states, profile) : Move(made);
        });
}

Result<void> ExchangeRetargetProfileReader::ReadOverrideSet(OverrideSet& set, StringView place,
                                                            RetargetProfile& profile) noexcept {
    using namespace exchange_retarget_profiles;
    set.isRead = true;
    const ExchangeRetargetPoseNames before = ChosenPoses(set.states.View(), base_.poses);
    ExchangeFieldReader reader = MakeReader(Row::OverrideSets, place);
    if (auto read = reader.ReadList(set.ops, "ops",
                                    [&](JsonValue op, usize number) noexcept {
                                        StringBuilder<PlaceBytes> at(context_.allocator);
                                        auto made = at.TryAppendFormat("{}.ops[{}]", place, number);
                                        return made ? ReadOpOverrides(op, at.View(), set.states,
                                                                      profile)
                                                    : Move(made);
                                    });
        !read) {
        return read;
    }

    const ExchangeRetargetPoseNames after = ChosenPoses(set.states.View(), base_.poses);
    profile.changesSourcePose = after.source != before.source;
    profile.changesTargetPose = after.target != before.target;
    profile.sourcePose = profile.changesSourcePose ? after.source : Name{};
    profile.targetPose = profile.changesTargetPose ? after.target : Name{};
    return Result<void>::Success();
}

Result<void> ExchangeRetargetProfileReader::ReadOverrideSets(JsonValue list,
                                                             Array<RetargetProfile>& out) noexcept {
    using namespace exchange_retarget_profiles;
    Array<OverrideSet> sets(context_.allocator);
    const usize first = out.Size();
    ExchangeFieldReader top = MakeReader(Row::OverrideSets, "data");
    StringBuilder<PlaceBytes> place(context_.allocator);
    if (auto read = top.ReadList(
            list, "overrideSets",
            [&](JsonValue item, usize index) noexcept -> Result<void> {
                place.Clear();
                if (auto made = place.TryAppendFormat("overrideSets[{}]", index); !made) {
                    return made;
                }

                RetargetProfile profile(context_.allocator);
                const ExchangeField fields[] = {
                    {"Name", profile.name},
                    {"ParentName", profile.parent},
                    {"bActiveByDefault", profile.isActiveByDefault},
                    ExchangeField::Ignored("ops"),
                };
                ExchangeFieldReader reader = MakeReader(Row::OverrideSets, place.View());
                if (auto done = reader.Read(item, fields); !done) {
                    return done;
                }

                OverrideSet set(context_.allocator);
                set.ops = Member(item, "ops");
                auto pushed = sets.TryPushBack(Move(set));
                return pushed ? out.TryPushBack(Move(profile)) : Move(pushed);
            });
        !read) {
        return read;
    }

    // 여러 칸이 함께 정하는 값은 parent가 바꾼 op에서 시작한다. 그래서 parent를 먼저 읽는다. 돌고
    // 도는 parent만 남으면 앞의 것을 에셋에서 시작한다.
    usize left = sets.Size();
    bool isStuck = false;
    while (left > 0) {
        const usize before = left;
        for (usize index = 0; index < sets.Size(); ++index) {
            if (sets[index].isRead) {
                continue;
            }

            usize parent = NotFound;
            const Name wanted = out[first + index].parent;
            for (usize other = 0; wanted != Name{} && other < sets.Size(); ++other) {
                if (parent == NotFound && other != index && out[first + other].name == wanted) {
                    parent = other;
                }
            }

            const bool isWaiting = parent != NotFound && !sets[parent].isRead;
            if (isWaiting && !isStuck) {
                continue;
            }

            isStuck = false;
            const bool hasParent = parent != NotFound && !isWaiting;
            const Span<const ExchangeRetargetOp> from =
                hasParent ? sets[parent].states.View() : Span<const ExchangeRetargetOp>(base_.ops);
            if (auto copied = CopyStates(from, sets[index].states); !copied) {
                return copied;
            }

            place.Clear();
            auto made = place.TryAppendFormat("overrideSets[{}]", index);
            if (auto read = made ? ReadOverrideSet(sets[index], place.View(), out[first + index])
                                 : Move(made);
                !read) {
                return read;
            }

            --left;
        }

        isStuck = left == before;
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
