#include "InspectorSource.h"

#include "Editors/ValueEditorSupport.h"

#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/PropertyPath.h>
#include <ToolElements/Inputs/TransformRowValue.h>

// Inspector 원본의 비율 행 쓰기다(Docs/Design/RocksStrata 29장 ST6d2c2 — UE 디테일 패널 배율 잠금:
// 한 축을 바꾸면 다른 축을 새 값 / 옛 값 비율로 맞춘다, 끌기는 시작 값 기준). UE는 보이는 값 하나의
// 비율이지만 Rocks는 대상마다 그 대상의 값으로 맞춘다.
namespace rocks::editor {

namespace {

// 비율 행 멤버 도구 이름이다(Core 벡터 미러의 x·y·z 순).
constexpr StringView RatioMemberNames[InspectorRatioMemberCount] = {"x", "y", "z"};

// start(x·y·z)의 axis를 value로 바꾸고 다른 축을 같은 비율로 맞춘 값을 out에 둔다. 시작 축이 0
// 근처면 다른 축은 시작 값이다(UiToolkit 34.3절 — TransformScaleRatioEpsilon).
void ScaleByRatio(const double* start, uint32 axis, double value, double* out) noexcept {
    const double base = start[axis];
    const bool scales = math::Abs(base) > ui::TransformScaleRatioEpsilon;
    for (uint32 index = 0; index < InspectorRatioMemberCount; ++index) {
        if (index == axis) {
            out[index] = value;
        } else {
            out[index] = scales ? start[index] * (value / base) : start[index];
        }
    }
}

} // namespace

bool InspectorSource::KeepsRatio(const InspectorNode& member) const noexcept {
    return preferences_ != nullptr && preferences_->Values().preserveScaleRatio &&
           member.parent != InspectorNoNode && table_.nodes[member.parent].keepsRatio;
}

Result<InspectorSource::RatioRow> InspectorSource::RatioNode(const InspectorNode& member) noexcept {
    if (member.parent == InspectorNoNode) {
        return Result<RatioRow>::Failure(ErrorCode::Unsupported);
    }

    InspectorNode& row = table_.nodes[member.parent];
    if (!row.keepsRatio || !HasMemberNodes(row)) {
        return Result<RatioRow>::Failure(ErrorCode::Unsupported);
    }

    RatioRow out;
    out.row = &row;
    bool found = false;
    for (uint32 index = 0; index < InspectorRatioMemberCount; ++index) {
        const uint64 memberKey = MemberKey(row.key, RatioMemberNames[index]);
        if (memberKey == 0) {
            return Result<RatioRow>::Failure(ErrorCode::Unsupported);
        }

        auto node = WritableNode(memberKey);
        if (!node) {
            return Result<RatioRow>::Failure(node.Error());
        }

        if (!IsNumericValueKind(node.Value()->value.kind)) {
            return Result<RatioRow>::Failure(ErrorCode::Unsupported);
        }

        out.members[index] = node.Value();
        if (node.Value() == &member) {
            out.axis = index;
            found = true;
        }
    }

    if (!found) {
        return Result<RatioRow>::Failure(ErrorCode::Unsupported);
    }

    return Result<RatioRow>::Success(out);
}

Result<void> InspectorSource::ReadRatios(const RatioRow& row, Array<double>& out) const noexcept {
    out.Clear();
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    const Span<const ObjectHandle> targets = TargetsOf(*row.row);
    if (auto reserved = out.TryReserve(targets.Size() * InspectorRatioMemberCount); !reserved) {
        return reserved;
    }

    FieldValue value(allocator_);
    for (const ObjectHandle target : targets) {
        for (const InspectorNode* member : row.members) {
            if (auto read = PathRead(registry, access, target, table_.PathOf(*member), value);
                !read) {
                return read;
            }

            const Optional<double> number = FieldNumber(value);
            if (!number) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            if (auto kept = out.TryPushBack(*number); !kept) {
                return kept;
            }
        }
    }

    return Result<void>::Success();
}

Result<CommandResult> InspectorSource::WriteRatios(const RatioRow& row, uint64 transaction,
                                                   Span<const double> starts, double value,
                                                   StringView title, bool skipSame) noexcept {
    const Span<const ObjectHandle> targets = TargetsOf(*row.row);
    if (starts.Size() != targets.Size() * InspectorRatioMemberCount) {
        // 끌기 동안 대상이 바뀌면 끌기는 버려진다(AbandonDrag) — 여기 오면 계약 위반이다.
        return Result<CommandResult>::Failure(ErrorCode::WrongContext);
    }

    FieldValue field(allocator_);
    CommandResult last{.status = CommandStatus::Success, .revision = readRevision_};
    for (usize index = 0; index < targets.Size(); ++index) {
        const double* start = &starts[index * InspectorRatioMemberCount];
        if (skipSame && start[row.axis] == value) {
            continue;
        }

        double next[InspectorRatioMemberCount] = {};
        ScaleByRatio(start, row.axis, value, next);
        for (uint32 member = 0; member < InspectorRatioMemberCount; ++member) {
            const InspectorNode& node = *row.members[member];
            if (auto converted = NumberToField(node.value.kind, next[member], field); !converted) {
                return Result<CommandResult>::Failure(converted.Error());
            }

            // 대상마다 값이 달라 대상 하나씩 쓴다(열린 Transaction 안이라 undo는 하나 — 회전 쓰기와
            // 같다).
            last = commands_->SetProperty(Header(AnyRevision, transaction),
                                          Span<const ObjectHandle>(&targets[index], 1),
                                          table_.PathOf(node), field, nullptr, title);
            if (!last.IsSuccess()) {
                return Result<CommandResult>::Success(last);
            }
        }
    }

    return Result<CommandResult>::Success(last);
}

Result<CommandResult> InspectorSource::WriteRatio(InspectorNode& member,
                                                  const FieldValue& value) noexcept {
    const Optional<double> number = FieldNumber(value);
    if (!number) {
        return Result<CommandResult>::Failure(ErrorCode::TypeMismatch);
    }

    auto row = RatioNode(member);
    if (!row) {
        return Result<CommandResult>::Failure(row.Error());
    }

    Array<double> starts(allocator_);
    if (auto read = ReadRatios(row.Value(), starts); !read) {
        return Result<CommandResult>::Failure(read.Error());
    }

    // 모든 대상이 이미 그 값이면 명령을 부르지 않는다(빈 undo를 남기지 않는다 — WriteField와 같다).
    const uint32 axis = row.Value().axis;
    bool changes = false;
    for (usize index = axis; index < starts.Size(); index += InspectorRatioMemberCount) {
        changes = changes || starts[index] != *number;
    }

    if (!changes) {
        return Result<CommandResult>::Success(
            CommandResult{.status = CommandStatus::Success, .revision = readRevision_});
    }

    const InspectorNode& node = *row.Value().row;
    String title(allocator_);
    if (auto titled = EditTitle(node, title); !titled) {
        return Result<CommandResult>::Failure(titled.Error());
    }

    const CommandResult begun = commands_->BeginTransaction(Header(readRevision_, 0), title.View());
    if (!begun.IsSuccess()) {
        AfterCommand(node, begun, "edit");
        return Result<CommandResult>::Success(begun);
    }

    auto wrote =
        WriteRatios(row.Value(), begun.transactionId, starts.View(), *number, title.View(), true);
    if (!wrote || !wrote.Value().IsSuccess()) {
        CancelMembers(node, begun.transactionId);
        if (wrote) {
            AfterCommand(node, wrote.Value(), "edit");
        }

        return wrote;
    }

    const CommandResult ended = commands_->EndTransaction(Header(AnyRevision, begun.transactionId));
    if (!ended.IsSuccess()) {
        CancelMembers(node, begun.transactionId);
    }

    AfterCommand(node, ended, "edit");
    return Result<CommandResult>::Success(ended);
}

Result<CommandResult> InspectorSource::BeginRatioDrag(uint64 key, InspectorNode& member) noexcept {
    auto row = RatioNode(member);
    if (!row) {
        return Result<CommandResult>::Failure(row.Error());
    }

    // 시작 x·y·z를 대상마다 기억한다(UE SliderScaleRatio — 단계마다 지금 값에서 비율을 다시 잡으면
    // 0을 지날 때 비율을 잃는다).
    if (auto read = ReadRatios(row.Value(), ratioStarts_); !read) {
        ratioStarts_.Clear();
        return Result<CommandResult>::Failure(read.Error());
    }

    const InspectorNode& node = *row.Value().row;
    String title(allocator_);
    if (auto titled = EditTitle(node, title); !titled) {
        ratioStarts_.Clear();
        return Result<CommandResult>::Failure(titled.Error());
    }

    const CommandResult begun = commands_->BeginTransaction(Header(readRevision_, 0), title.View());
    if (!begun.IsSuccess()) {
        ratioStarts_.Clear();
        AfterCommand(node, begun, "start dragging");
        return Result<CommandResult>::Success(begun);
    }

    dragKey_ = key;
    dragTransaction_ = begun.transactionId;
    dragKind_ = DragKind::Ratio;
    return Result<CommandResult>::Success(begun);
}

Result<CommandResult> InspectorSource::StepRatioDrag(uint64 key, const FieldValue& value,
                                                     bool commit) noexcept {
    const Optional<double> number = FieldNumber(value);
    if (!number) {
        return Result<CommandResult>::Failure(ErrorCode::TypeMismatch);
    }

    const InspectorNode* member = table_.Find(key);
    if (member == nullptr) {
        return Result<CommandResult>::Failure(ErrorCode::NotFound);
    }

    auto row = RatioNode(*member);
    if (!row) {
        return Result<CommandResult>::Failure(row.Error());
    }

    // 모든 대상이 시작 축 값으로 끝난 끌기(제자리 놓기)는 기록 없이 취소한다(숫자 칸 끌기와 같다).
    const uint32 axis = row.Value().axis;
    if (commit) {
        bool moved = false;
        for (usize index = axis; index < ratioStarts_.Size(); index += InspectorRatioMemberCount) {
            moved = moved || ratioStarts_[index] != *number;
        }

        if (!moved) {
            return CancelDrag(key);
        }
    }

    const InspectorNode& node = *row.Value().row;
    String title(allocator_);
    if (auto titled = EditTitle(node, title); !titled) {
        return Result<CommandResult>::Failure(titled.Error());
    }

    auto wrote = WriteRatios(row.Value(), dragTransaction_, ratioStarts_.View(), *number,
                             title.View(), false);
    if (!wrote) {
        return wrote;
    }

    if (!wrote.Value().IsSuccess()) {
        // 끌기 중 실패는 끌기를 남긴다(다음 걸음·Cancel). 확정 실패는 시작 값으로 되돌려 끌기를
        // 지운다(열린 Transaction에 갇히지 않게 — 29장 ST6 리뷰).
        AfterCommand(node, wrote.Value(), commit ? "finish dragging" : "drag");
        if (commit) {
            DropFailedDrag();
        }

        return wrote;
    }

    if (!commit) {
        // 끌기 중에는 멤버 행만 다시 읽는다(StepDrag와 같다).
        for (InspectorNode* written : row.Value().members) {
            ReadOne(*written);
        }

        return wrote;
    }

    const CommandResult ended = commands_->EndTransaction(Header(AnyRevision, dragTransaction_));
    if (!ended.IsSuccess()) {
        AfterCommand(node, ended, "finish dragging");
        DropFailedDrag();
        return Result<CommandResult>::Success(ended);
    }

    ClearDrag();
    ReadValues();
    return Result<CommandResult>::Success(ended);
}

} // namespace rocks::editor
