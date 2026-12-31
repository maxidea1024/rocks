#include "InspectorSource.h"

#include "Editors/ValueEditorSupport.h"
#include "InspectorLog.h"
#include "InspectorStructShapes.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/PropertyPath.h>

// Inspector 원본의 quaternion 행 회전 편집이다(Docs/Design/RocksStrata 29장 ST6d2b — UE
// FComponentTransformDetails 회전 슬라이더: 시작 때 구성 요소마다 Rotator를 기억하고 그 축만 바꿔
// 쓴다, 슬라이더는 Transaction 하나).
namespace rocks::editor {

namespace {

// quaternion 멤버 도구 이름이다(Core quaternion 미러의 x·y·z·w 순).
constexpr StringView RotationMemberNames[InspectorRotationMemberCount] = {"x", "y", "z", "w"};

// rotator의 axis 각이다.
double& RotationAxisAngle(Rotator<double>& rotator, InspectorRotationAxis axis) noexcept {
    switch (axis) {
    case InspectorRotationAxis::Roll:
        return rotator.roll;
    case InspectorRotationAxis::Pitch:
        return rotator.pitch;
    case InspectorRotationAxis::Yaw:
        break;
    }

    return rotator.yaw;
}

// 축 각을 같다고 볼 차이(도)다 — quaternion → Euler 왕복 오차(같은 축 각의 대상끼리도
// 다른 축이 다르면 끝자리가 흔들린다)를 넘는 차이만 다름이다.
constexpr double RotationAxisSameDegrees = 1e-6;

// 두 축 각이 왕복 오차 안에서 같은지다. 이미 그 각인 대상을 거르는 데도 쓴다(정확히 비교하면 끝자리
// 오차만으로 빈 undo가 남고, 그 오차는 플랫폼 수학 함수마다 다르다).
bool IsSameAxisAngle(double a, double b) noexcept {
    return math::Abs(a - b) <= RotationAxisSameDegrees;
}

bool IsRotationAxis(InspectorRotationAxis axis) noexcept {
    return axis == InspectorRotationAxis::Roll || axis == InspectorRotationAxis::Pitch ||
           axis == InspectorRotationAxis::Yaw;
}

} // namespace

Result<InspectorSource::RotationRow> InspectorSource::RotationNode(uint64 key,
                                                                   bool writable) noexcept {
    InspectorNode* row = table_.Find(key);
    if (row == nullptr) {
        return Result<RotationRow>::Failure(ErrorCode::NotFound);
    }

    if (!HasMemberNodes(*row) || !IsInspectorQuaternionType(row->value.type)) {
        return Result<RotationRow>::Failure(ErrorCode::Unsupported);
    }

    if (writable && (!CanEdit() || RefusesWrite(*row))) {
        return Result<RotationRow>::Failure(ErrorCode::PermissionDenied);
    }

    RotationRow out;
    out.row = row;
    for (uint32 index = 0; index < InspectorRotationMemberCount; ++index) {
        const uint64 memberKey = MemberKey(key, RotationMemberNames[index]);
        if (memberKey == 0) {
            return Result<RotationRow>::Failure(ErrorCode::Unsupported);
        }

        InspectorNode* member = nullptr;
        if (writable) {
            auto found = WritableNode(memberKey);
            if (!found) {
                return Result<RotationRow>::Failure(found.Error());
            }

            member = found.Value();
        } else {
            member = table_.Find(memberKey);
            if (member == nullptr) {
                return Result<RotationRow>::Failure(ErrorCode::NotFound);
            }
        }

        if (!IsNumericValueKind(member->value.kind)) {
            return Result<RotationRow>::Failure(ErrorCode::Unsupported);
        }

        out.members[index] = member;
    }

    out.kind = out.members[0]->value.kind;
    return Result<RotationRow>::Success(out);
}

Result<void> InspectorSource::ReadRotations(const RotationRow& row,
                                            Array<Rotator<double>>& out) const noexcept {
    out.Clear();
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    const Span<const ObjectHandle> targets = TargetsOf(*row.row);
    if (auto reserved = out.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    FieldValue value(allocator_);
    for (const ObjectHandle target : targets) {
        double parts[InspectorRotationMemberCount] = {};
        for (uint32 index = 0; index < InspectorRotationMemberCount; ++index) {
            if (auto read =
                    PathRead(registry, access, target, table_.PathOf(*row.members[index]), value);
                !read) {
                return read;
            }

            const Optional<double> number = FieldNumber(value);
            if (!number) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            parts[index] = *number;
        }

        auto euler =
            Rotator<double>::TryFromQuaternion(Quatd(parts[0], parts[1], parts[2], parts[3]));
        if (!euler) {
            return Result<void>::Failure(euler.Error());
        }

        if (auto kept = out.TryPushBack(euler.Value()); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void>
InspectorSource::ReadRotationAxes(uint64 key,
                                  Optional<double> (&out)[InspectorRotationAxisCount]) noexcept {
    for (Optional<double>& axis : out) {
        axis = Optional<double>{};
    }

    auto row = RotationNode(key, false);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    Array<Rotator<double>> rotations(allocator_);
    if (auto read = ReadRotations(row.Value(), rotations); !read) {
        return read;
    }

    if (rotations.IsEmpty()) {
        return Result<void>::Success();
    }

    for (uint32 index = 0; index < InspectorRotationAxisCount; ++index) {
        const auto axis = static_cast<InspectorRotationAxis>(index);
        Rotator<double> first = rotations[0];
        const double angle = RotationAxisAngle(first, axis);
        bool same = true;
        for (Rotator<double> rotation : rotations) {
            same = same && IsSameAxisAngle(RotationAxisAngle(rotation, axis), angle);
        }

        if (same) {
            out[index] = angle;
        }
    }

    return Result<void>::Success();
}

Result<CommandResult> InspectorSource::WriteRotations(const RotationRow& row, uint64 transaction,
                                                      Span<const Rotator<double>> starts,
                                                      InspectorRotationAxis axis, double degrees,
                                                      StringView title, bool skipSame,
                                                      uint32& written) noexcept {
    written = 0;
    const Span<const ObjectHandle> targets = TargetsOf(*row.row);
    if (starts.Size() != targets.Size()) {
        // 끌기 동안 대상이 바뀌면 끌기는 버려진다(AbandonDrag) — 여기 오면 계약 위반이다.
        return Result<CommandResult>::Failure(ErrorCode::WrongContext);
    }

    FieldValue values[InspectorRotationMemberCount] = {
        FieldValue(allocator_), FieldValue(allocator_), FieldValue(allocator_),
        FieldValue(allocator_)};
    CommandResult last{.status = CommandStatus::Success, .revision = readRevision_};
    for (usize index = 0; index < targets.Size(); ++index) {
        Rotator<double> rotator = starts[index];
        double& angle = RotationAxisAngle(rotator, axis);
        if (skipSame && IsSameAxisAngle(angle, degrees)) {
            continue;
        }

        angle = degrees;
        const Quatd quat = rotator.ToQuaternion();
        const double parts[InspectorRotationMemberCount] = {quat.x, quat.y, quat.z, quat.w};
        for (uint32 member = 0; member < InspectorRotationMemberCount; ++member) {
            if (auto converted = NumberToField(row.kind, parts[member], values[member]);
                !converted) {
                return Result<CommandResult>::Failure(converted.Error());
            }

            // 대상마다 값이 달라 대상 하나씩 쓴다(열린 Transaction 안이라 undo는 하나 — 기록부는
            // (owner, 필드)의 첫 기록만 둔다).
            last = commands_->SetProperty(
                Header(AnyRevision, transaction), Span<const ObjectHandle>(&targets[index], 1),
                table_.PathOf(*row.members[member]), values[member], nullptr, title);
            if (!last.IsSuccess()) {
                return Result<CommandResult>::Success(last);
            }
        }

        ++written;
    }

    return Result<CommandResult>::Success(last);
}

Result<CommandResult> InspectorSource::SetRotationAxis(uint64 key, InspectorRotationAxis axis,
                                                       double degrees) noexcept {
    if (!IsRotationAxis(axis)) {
        return Result<CommandResult>::Failure(ErrorCode::InvalidArgument);
    }

    auto row = RotationNode(key);
    if (!row) {
        return Result<CommandResult>::Failure(row.Error());
    }

    if (dragKey_ != 0) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    Array<Rotator<double>> starts(allocator_);
    if (auto read = ReadRotations(row.Value(), starts); !read) {
        return Result<CommandResult>::Failure(read.Error());
    }

    // 모든 대상이 이미 그 각이면 명령을 부르지 않는다(빈 undo를 남기지 않는다 — WriteField와 같다).
    bool changes = false;
    for (Rotator<double>& start : starts) {
        changes = changes || !IsSameAxisAngle(RotationAxisAngle(start, axis), degrees);
    }

    if (!changes) {
        return Result<CommandResult>::Success(
            CommandResult{.status = CommandStatus::Success, .revision = readRevision_});
    }

    String title(allocator_);
    if (auto titled = EditTitle(*row.Value().row, title); !titled) {
        return Result<CommandResult>::Failure(titled.Error());
    }

    const InspectorNode& node = *row.Value().row;
    const CommandResult begun = commands_->BeginTransaction(Header(readRevision_, 0), title.View());
    if (!begun.IsSuccess()) {
        AfterCommand(node, begun, "edit");
        return Result<CommandResult>::Success(begun);
    }

    uint32 written = 0;
    auto wrote = WriteRotations(row.Value(), begun.transactionId, starts.View(), axis, degrees,
                                title.View(), true, written);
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

Result<CommandResult> InspectorSource::BeginRotationDrag(uint64 key) noexcept {
    auto row = RotationNode(key);
    if (!row) {
        return Result<CommandResult>::Failure(row.Error());
    }

    if (dragKey_ != 0) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    // 시작 Euler를 대상마다 기억한다(UE ObjectToRelativeRotationMap — 단계마다 quaternion에서 다시
    // 읽으면 Euler가 뒤집힐 수 있다).
    if (auto read = ReadRotations(row.Value(), rotationStarts_); !read) {
        rotationStarts_.Clear();
        return Result<CommandResult>::Failure(read.Error());
    }

    String title(allocator_);
    if (auto titled = EditTitle(*row.Value().row, title); !titled) {
        rotationStarts_.Clear();
        return Result<CommandResult>::Failure(titled.Error());
    }

    const CommandResult begun = commands_->BeginTransaction(Header(readRevision_, 0), title.View());
    if (!begun.IsSuccess()) {
        rotationStarts_.Clear();
        AfterCommand(*row.Value().row, begun, "start dragging");
        return Result<CommandResult>::Success(begun);
    }

    dragKey_ = key;
    dragTransaction_ = begun.transactionId;
    dragKind_ = DragKind::Rotation;
    return Result<CommandResult>::Success(begun);
}

Result<CommandResult> InspectorSource::StepRotationDrag(uint64 key, InspectorRotationAxis axis,
                                                        double degrees, bool commit) noexcept {
    if (key == 0 || dragKey_ != key || dragKind_ != DragKind::Rotation) {
        return Result<CommandResult>::Failure(ErrorCode::WrongContext);
    }

    if (!IsRotationAxis(axis)) {
        return Result<CommandResult>::Failure(ErrorCode::InvalidArgument);
    }

    auto row = RotationNode(key);
    if (!row) {
        return Result<CommandResult>::Failure(row.Error());
    }

    const InspectorNode& node = *row.Value().row;
    // 모든 대상이 시작 각으로 끝난 끌기(제자리 놓기)는 기록 없이 취소한다(숫자 칸 끌기와 같다).
    if (commit) {
        bool moved = false;
        for (Rotator<double>& start : rotationStarts_) {
            moved = moved || !IsSameAxisAngle(RotationAxisAngle(start, axis), degrees);
        }

        if (!moved) {
            return CancelDrag(key);
        }
    }

    String title(allocator_);
    if (auto titled = EditTitle(node, title); !titled) {
        return Result<CommandResult>::Failure(titled.Error());
    }

    uint32 written = 0;
    auto wrote = WriteRotations(row.Value(), dragTransaction_, rotationStarts_.View(), axis,
                                degrees, title.View(), false, written);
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
        // 끌기 중에는 멤버 행만 다시 읽는다(StepDrag와 같다 — 값 칸은 끌기 칸을 다시 보이지
        // 않는다).
        for (InspectorNode* member : row.Value().members) {
            ReadOne(*member);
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
