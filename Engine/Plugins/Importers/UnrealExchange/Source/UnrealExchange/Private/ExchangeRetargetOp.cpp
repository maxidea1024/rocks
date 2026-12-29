#include "ExchangeRetargetOp.h"

// UE 리타깃 op의 설정을 읽는다(Docs/Design/UnrealExchange 26.4절).

namespace rocks::exchange_detail {

namespace exchange_retarget_op {

// 사슬마다의 줄을 가진 설정이면 그 목록으로 use(Array<Row>&)를 부르고, 아니면 none을 돌려준다.
template <class Out, class Op, class Function>
Out WithChainRows(Op& op, Out none, Function&& use) noexcept {
    using Kind = ExchangeRetargetOpKind;
    switch (op.kind) {
    case Kind::Chain:
        return use(op.step.chain.chains);
    case Kind::Ik:
        return use(op.step.ik.chains);
    case Kind::StretchChain:
        return use(op.step.stretchChain.chains);
    case Kind::AlignPole:
        return use(op.step.alignPole.chains);
    case Kind::ChainGoal:
        return use(op.step.chainGoal.chains);
    case Kind::BlendToSourceGoal:
        return use(op.step.blendToSourceGoal.chains);
    case Kind::OffsetGoal:
        return use(op.step.offsetGoal.chains);
    case Kind::ScaleGoal:
        return use(op.step.scaleGoal.chains);
    case Kind::StrideWarpGoal:
        return use(op.step.strideWarpGoal.chains);
    case Kind::SpeedPlantGoal:
        return use(op.step.speedPlantGoal.chains);
    case Kind::FloorGoal:
        return use(op.step.floorGoal.chains);
    default:
        return none;
    }
}

// base의 사슬의 줄 from을 op의 줄 row에 베낀다. 두 op은 종류가 같다.
void CopyChainRow(const ExchangeRetargetOp& base, usize from, ExchangeRetargetOp& op,
                  usize row) noexcept {
    (void)WithChainRows(op, false, [&](auto& rows) noexcept {
        using Row = RemoveReferenceT<decltype(rows[0])>;
        return WithChainRows(base, false, [&](const auto& others) noexcept {
            if constexpr (IsSameV<const Row&, decltype(others[0])>) {
                rows[row] = others[from];
            }

            return true;
        });
    });
}

// 줄 하나의 발가락들을 읽는다.
Result<void> ReadToes(JsonValue toes, ExchangeFieldReader& reader, ExchangeRetargetOp& op,
                      usize row) noexcept {
    FloorGoalStepSettings& floor = op.step.floorGoal;
    op.floorUses[row].firstToe = floor.toes.Size();
    return reader.ReadList(toes, "AllToes", [&](JsonValue item, usize) noexcept -> Result<void> {
        FloorToeSettings toe;
        toe.chain = floor.chains[row].chain;
        if (auto pushed = floor.toes.TryPushBack(toe); !pushed) {
            return pushed;
        }

        ++op.floorUses[row].toeCount;
        return VisitRetargetToeFields(
            op, floor.toes.Size() - 1,
            [&](Span<const ExchangeField> fields) noexcept { return reader.Read(item, fields); });
    });
}

} // namespace exchange_retarget_op

bool ExchangeRetargetOp::HasChainRows() const noexcept {
    return exchange_retarget_op::WithChainRows(*this, false,
                                               [](const auto&) noexcept { return true; });
}

usize ExchangeRetargetOp::RowCount() const noexcept {
    using Kind = ExchangeRetargetOpKind;
    switch (kind) {
    case Kind::PinBone:
        return step.pinBone.pins.Size();
    case Kind::CopySourcePose:
        return step.copySourcePose.excludedBones.Size();
    case Kind::FilterBone:
        return step.filterBone.bones.Size();
    case Kind::Curves:
        return curveMaps.Size();
    default:
        return exchange_retarget_op::WithChainRows(
            *this, usize{0}, [](const auto& rows) noexcept { return rows.Size(); });
    }
}

Result<void> ExchangeRetargetOp::AddRow() noexcept {
    using Kind = ExchangeRetargetOpKind;
    // 줄보다 먼저 더한다. 실패해도 줄마다 값이 있다.
    Result<void> extra = Result<void>::Success();
    switch (kind) {
    case Kind::PinBone:
        return step.pinBone.pins.TryPushBack(PinBonePair{});
    case Kind::CopySourcePose:
        return step.copySourcePose.excludedBones.TryPushBack(Name{});
    case Kind::FilterBone:
        return step.filterBone.bones.TryPushBack(Name{});
    case Kind::Curves:
        return curveMaps.TryPushBack(RetargetCurveMap{});
    case Kind::Ik:
        extra = ikEnabled.TryPushBack(true);
        if (extra) {
            extra = goalAlphas.TryPushBack(ExchangeRetargetGoalAlpha{});
        }

        break;
    case Kind::ChainGoal:
        extra = goalsEnabled.TryPushBack(true);
        break;
    case Kind::FloorGoal:
        extra = floorUses.TryPushBack(ExchangeRetargetFloorUse{});
        break;
    default:
        break;
    }

    if (!extra) {
        return extra;
    }

    return exchange_retarget_op::WithChainRows(*this,
                                               Result<void>::Failure(ErrorCode::InvalidArgument),
                                               [](auto& rows) noexcept -> Result<void> {
                                                   using Row = RemoveReferenceT<decltype(rows[0])>;
                                                   return rows.TryPushBack(Row{});
                                               });
}

Name ExchangeRetargetOp::RowChain(usize row) const noexcept {
    return exchange_retarget_op::WithChainRows(
        *this, Name{}, [&](const auto& rows) noexcept { return rows[row].chain; });
}

void ExchangeRetargetOp::SetRowChain(usize row, Name chain) noexcept {
    (void)exchange_retarget_op::WithChainRows(*this, false, [&](auto& rows) noexcept {
        rows[row].chain = chain;
        return true;
    });
}

usize ExchangeRetargetOp::FindRow(Name chain) const noexcept {
    if (HasChainRows()) {
        for (usize row = 0; row < RowCount(); ++row) {
            if (RowChain(row) == chain) {
                return row;
            }
        }
    }

    return NumericLimits<usize>::Max();
}

Result<void> ExchangeRetargetOp::CopyLayout(const ExchangeRetargetOp& base) noexcept {
    kind = base.kind;
    isUeEnabled = base.isUeEnabled;
    copiesBasePose = base.copiesBasePose;
    overridesSourcePose = base.overridesSourcePose;
    sourcePose = base.sourcePose;
    overridesTargetPose = base.overridesTargetPose;
    targetPose = base.targetPose;
    for (usize row = 0; row < base.RowCount(); ++row) {
        if (auto added = AddRow(); !added) {
            return added;
        }

        SetRowChain(row, base.RowChain(row));
    }

    for (usize row = 0; row < base.ikEnabled.Size(); ++row) {
        ikEnabled[row] = base.ikEnabled[row];
        goalAlphas[row] = base.goalAlphas[row];
    }

    for (usize row = 0; row < base.goalsEnabled.Size(); ++row) {
        goalsEnabled[row] = base.goalsEnabled[row];
    }

    for (usize row = 0; row < base.floorUses.Size(); ++row) {
        floorUses[row] = base.floorUses[row];
    }

    return step.floorGoal.toes.TryAppend(base.step.floorGoal.toes.View());
}

Result<void> ExchangeRetargetOp::AddStoppedRows(const ExchangeRetargetOp& base) noexcept {
    using namespace exchange_retarget_op;
    using Kind = ExchangeRetargetOpKind;
    for (usize from = 0; HasChainRows() && from < base.RowCount(); ++from) {
        if (FindRow(base.RowChain(from)) != NumericLimits<usize>::Max()) {
            continue;
        }

        const usize row = RowCount();
        if (auto added = AddRow(); !added) {
            return added;
        }

        CopyChainRow(base, from, *this, row);
        switch (kind) {
        case Kind::Chain:
            step.chain.chains[row].isEnabled = false;
            break;
        case Kind::Ik:
            // UE의 IK op은 줄이 없는 목표도 푼다. 원본의 자리로 옮기지 않을 뿐이다.
            step.ik.chains[row].positionAlpha = 0.0f;
            step.ik.chains[row].rotationAlpha = 0.0f;
            goalAlphas[row] = base.goalAlphas[from];
            goalAlphas[row].isOverridden = false;
            break;
        case Kind::StretchChain:
            step.stretchChain.chains[row].isEnabled = false;
            break;
        case Kind::AlignPole:
            step.alignPole.chains[row].isEnabled = false;
            break;
        case Kind::ChainGoal:
            step.chainGoal.chains[row].isEnabled = false;
            break;
        case Kind::BlendToSourceGoal:
            step.blendToSourceGoal.chains[row].blendToSource = 0.0f;
            break;
        case Kind::OffsetGoal:
            step.offsetGoal.chains[row].alpha = 0.0f;
            break;
        case Kind::ScaleGoal:
            step.scaleGoal.chains[row].scaleVertical = 1.0f;
            step.scaleGoal.chains[row].scaleHorizontal = 1.0f;
            step.scaleGoal.chains[row].scaleAlongChain = 1.0f;
            break;
        case Kind::StrideWarpGoal:
            step.strideWarpGoal.chains[row].isEnabled = false;
            break;
        case Kind::SpeedPlantGoal:
            step.speedPlantGoal.chains[row].alpha = 0.0f;
            break;
        case Kind::FloorGoal: {
            step.floorGoal.chains[row].isEnabled = false;
            ExchangeRetargetFloorUse& uses = floorUses[row];
            uses = base.floorUses[from];
            uses.firstToe = step.floorGoal.toes.Size();
            const Span<const FloorToeSettings> toes = base.step.floorGoal.toes.View();
            if (auto added = step.floorGoal.toes.TryAppend(
                    toes.Slice(base.floorUses[from].firstToe, uses.toeCount));
                !added) {
                return added;
            }

            break;
        }
        default:
            break;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRetargetOp::AppendRowPath(usize row, StringBuilderBase& out) const noexcept {
    switch (kind) {
    case ExchangeRetargetOpKind::PinBone:
        return out.TryAppendFormat("settings.pins[{}].", row);
    case ExchangeRetargetOpKind::CopySourcePose:
        return out.TryAppendFormat("settings.excludedBones[{}]", row);
    case ExchangeRetargetOpKind::FilterBone:
        return out.TryAppendFormat("settings.bones[{}]", row);
    default:
        return Result<void>::Success();
    }
}

void ExchangeRetargetOp::Finish() noexcept {
    step.isEnabled = isUeEnabled && copiesBasePose;
    for (usize row = 0; row < ikEnabled.Size(); ++row) {
        const ExchangeRetargetGoalAlpha& alpha = goalAlphas[row];
        RetargetIkChainSettings& chain = step.ik.chains[row];
        chain.isEnabled = ikEnabled[row];
        chain.overridesGoalAlpha = alpha.isOverridden || alpha.HasRigAlpha();
        chain.goalPositionAlpha = alpha.Position();
        chain.goalRotationAlpha = alpha.Rotation();
    }

    for (usize row = 0; row < floorUses.Size(); ++row) {
        const ExchangeRetargetFloorUse& uses = floorUses[row];
        step.floorGoal.chains[row].usesFoot = uses.usesFoot || uses.usesToes;
        step.floorGoal.chains[row].toeAlpha = uses.usesToes ? uses.toeAlpha : 0.0f;
    }
}

Name FindRetargetSourceChain(Span<const RetargetChainMap> pairs, Name target) noexcept {
    for (const RetargetChainMap& pair : pairs) {
        if (pair.targetChain == target) {
            return pair.sourceChain;
        }
    }

    return Name{};
}

Result<void> ReadRetargetChainMap(JsonValue mapping, ExchangeFieldReader& reader,
                                  ExchangeRetargetOp& op) noexcept {
    using Field = ExchangeField;
    if (!mapping.IsValid()) {
        return Result<void>::Success();
    }

    const Field fields[] = {
        Field::Ignored("ChainMap"),
        // 짝을 만들 때 쓴 rig다. 짝의 이름은 리타깃의 rig에서 찾는다.
        Field::Ignored("SourceIKRig"),
        Field::Ignored("TargetIKRig"),
    };
    if (auto read = reader.Read(mapping, fields); !read) {
        return read;
    }

    return reader.ReadList(Member(mapping, "ChainMap"), "ChainMap",
                           [&](JsonValue item, usize) noexcept -> Result<void> {
                               RetargetChainMap pair;
                               const Field pairFields[] = {
                                   {"TargetChainName", pair.targetChain},
                                   {"SourceChainName", pair.sourceChain},
                               };
                               auto read = reader.Read(item, pairFields);
                               return read ? op.chainMap.TryPushBack(pair) : Move(read);
                           });
}

Result<void> ReadRetargetOpSettings(JsonValue settings, ExchangeFieldReader& reader,
                                    ExchangeRetargetOp& op) noexcept {
    using Fields = Span<const ExchangeField>;
    auto read = VisitRetargetSharedFields(op, [&](Fields shared) noexcept {
        return VisitRetargetSettingsFields(
            op, [&](Fields fields) noexcept { return reader.Read(settings, fields, shared); });
    });
    const StringView rowsKey = ExchangeRetargetOpTypes[static_cast<usize>(op.kind)].rows;
    if (!read) {
        return read;
    }

    if (!rowsKey.IsEmpty()) {
        read = reader.ReadList(
            Member(settings, rowsKey), rowsKey,
            [&](JsonValue item, usize row) noexcept -> Result<void> {
                if (auto added = op.AddRow(); !added) {
                    return added;
                }

                auto done = VisitRetargetRowFields(
                    op, row, [&](Fields fields) noexcept { return reader.Read(item, fields); });
                return done && op.kind == ExchangeRetargetOpKind::FloorGoal
                           ? exchange_retarget_op::ReadToes(Member(Member(item, "Toes"), "AllToes"),
                                                            reader, op, row)
                           : Move(done);
            });
        if (!read) {
            return read;
        }
    }

    op.Finish();
    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
