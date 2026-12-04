#include <Object/EditCondition.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Text/StringView.h>
#include <Object/FunctionCall.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <Platform/Sync.h>

// 편집 조건 평가기다(Docs/Design/EditorMetadata 3.4·3.4.1절). 후위 표를 주인마다 스택으로 돌리고
// 결과를 합친다. 표 모양은 등록이 이미 봤다(TypeRegistryEditorMeta.cpp ValidProgram — 스택 깊이·
// 연산 종류·필드 ID). 값 종류가 표와 어긋나면(스키마 불일치) TypeMismatch로 돌려준다.
namespace rocks {

namespace {

// 편집 조건 진단 범주다.
inline constexpr LogCategory LogEditCondition{"Object.EditCondition"};

// 로그 한 번 판정 표의 크기다(가득 차면 더 적지 않고 로그 시스템 rate limit에 맡긴다 — 3.4.1절).
inline constexpr usize MaxLoggedEditConditionFailures = 64;

struct LoggedEditConditionFailure {
    Guid field{};
    // 표 주소(등록 블록 안 — EnableIf·ShowIf를 가른다)다.
    const EditConditionOp* program = nullptr;
    ErrorCode code = ErrorCode::None;
};

platform::Mutex& EditConditionLogGate() noexcept {
    static platform::Mutex gate;
    return gate;
}

// (field, program, code)를 처음 보면 기록하고 참이다. 표가 가득 차면 늘 참이다.
bool FirstEditConditionFailure(const Guid& field, const EditConditionOp* program,
                               ErrorCode code) noexcept {
    static LoggedEditConditionFailure logged[MaxLoggedEditConditionFailures];
    static usize count = 0;
    platform::LockGuard lock(EditConditionLogGate());
    for (usize index = 0; index < count; ++index) {
        if (logged[index].field == field && logged[index].program == program &&
            logged[index].code == code) {
            return false;
        }
    }

    if (count < MaxLoggedEditConditionFailures) {
        logged[count++] = LoggedEditConditionFailure{field, program, code};
    }

    return true;
}

// 스택 칸이다. 부호 있는 정수와 enum은 int64, 부호 없는 정수는 uint64, 실수는 double이다.
enum class ConditionSlotKind : uint8 {
    Bool,
    Signed,
    Unsigned,
    Real,
    Null,
    Reference,
};

struct ConditionSlot {
    ConditionSlotKind kind = ConditionSlotKind::Bool;
    bool boolean = false;
    int64 integer = 0;
    uint64 unsignedValue = 0;
    double real = 0.0;
    // Reference 칸이 null인지다.
    bool null = false;
};

ConditionSlot ConditionBool(bool value) noexcept {
    ConditionSlot slot;
    slot.kind = ConditionSlotKind::Bool;
    slot.boolean = value;
    return slot;
}

// 읽은 필드 값을 칸으로 옮긴다. 편집 조건에 쓸 수 없는 종류면 TypeMismatch다.
Result<ConditionSlot> ConditionSlotFromValue(const FieldValue& value) noexcept {
    ConditionSlot slot;
    switch (value.kind) {
    case ValueKind::Bool:
        return Result<ConditionSlot>::Success(ConditionBool(value.boolean));
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::Enum:
        slot.kind = ConditionSlotKind::Signed;
        slot.integer = value.signedInteger;
        return Result<ConditionSlot>::Success(slot);
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        slot.kind = ConditionSlotKind::Unsigned;
        slot.unsignedValue = value.unsignedInteger;
        return Result<ConditionSlot>::Success(slot);
    case ValueKind::Float32:
        slot.kind = ConditionSlotKind::Real;
        slot.real = static_cast<double>(value.float32);
        return Result<ConditionSlot>::Success(slot);
    case ValueKind::Float64:
        slot.kind = ConditionSlotKind::Real;
        slot.real = value.float64;
        return Result<ConditionSlot>::Success(slot);
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
        slot.kind = ConditionSlotKind::Reference;
        slot.null = value.reference == ObjectHandle{};
        return Result<ConditionSlot>::Success(slot);
    case ValueKind::ClassReference:
        slot.kind = ConditionSlotKind::Reference;
        slot.null = value.guid == Guid{};
        return Result<ConditionSlot>::Success(slot);
    case ValueKind::SoftObjectReference:
        slot.kind = ConditionSlotKind::Reference;
        slot.null = value.guid == Guid{} && value.string.IsEmpty();
        return Result<ConditionSlot>::Success(slot);
    default:
        return Result<ConditionSlot>::Failure(ErrorCode::TypeMismatch);
    }
}

Result<ConditionSlot> LoadConditionField(const EditConditionTarget& target,
                                         const EditConditionOwner& owner,
                                         const Guid& field) noexcept {
    const usize prefix = owner.ownerPath.steps.Size();
    if (prefix + 1 > MaxPropertyPathSteps) {
        return Result<ConditionSlot>::Failure(ErrorCode::InvalidArgument);
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < prefix; ++index) {
        steps[index] = owner.ownerPath.steps[index];
    }

    steps[prefix] = PathStep{field, 0, PathSelector::None};
    const PropertyPath path{Span<const PathStep>(steps, prefix + 1), owner.ownerPath.keys};
    FieldValue value(*target.allocator);
    if (auto read = PathRead(*target.registry, *target.access, owner.target, path, value); !read) {
        return Result<ConditionSlot>::Failure(read.Error());
    }

    auto slot = ConditionSlotFromValue(value);
    if (!slot || value.kind != ValueKind::WeakObjectReference || slot.Value().null) {
        return slot;
    }

    // Weak 대상이 이미 소멸했으면 null이다(UE TWeakObjectPtr::Get이 null — 3.4.1절).
    auto resolved = target.registry->Resolve<Object>(*target.access, value.reference);
    if (!resolved) {
        if (resolved.Error() != ErrorCode::StaleHandle &&
            resolved.Error() != ErrorCode::Destroyed) {
            return Result<ConditionSlot>::Failure(resolved.Error());
        }

        ConditionSlot gone = slot.Value();
        gone.null = true;
        return Result<ConditionSlot>::Success(gone);
    }

    return slot;
}

Result<ConditionSlot> CallConditionFunction(const EditConditionTarget& target,
                                            const EditConditionOwner& owner,
                                            const EditConditionOp& op) noexcept {
    ObjectHandle self{};
    if (!op.staticCall) {
        // 멤버 함수는 주인이 게시된 객체일 때만 부른다(struct 주인은 MetaCompiler가 거부한 형식).
        if (owner.target.GetKind() != PathTarget::Kind::Object ||
            owner.ownerPath.steps.Size() != 0) {
            return Result<ConditionSlot>::Failure(ErrorCode::InvalidArgument);
        }

        self = owner.target.Object();
    }

    auto function = target.types->FindFunction(op.functionType, op.function);
    if (!function) {
        return Result<ConditionSlot>::Failure(function.Error());
    }

    FunctionCall call(*target.allocator, Move(function.Value()));
    if (auto prepared = call.Prepare(); !prepared) {
        return Result<ConditionSlot>::Failure(prepared.Error());
    }

    if (auto invoked = call.Invoke(*target.registry, *target.access, self); !invoked) {
        return Result<ConditionSlot>::Failure(invoked.Error());
    }

    if (call.FunctionError() != ErrorCode::None) {
        return Result<ConditionSlot>::Failure(call.FunctionError());
    }

    FieldValue result(*target.allocator);
    if (auto read = call.ReadResult(result); !read) {
        return Result<ConditionSlot>::Failure(read.Error());
    }

    if (result.kind != ValueKind::Bool) {
        return Result<ConditionSlot>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<ConditionSlot>::Success(ConditionBool(result.boolean));
}

// 두 칸의 순서다(-1·0·1). 같은 종류의 숫자가 아니면 거짓을 돌려준다.
bool ConditionOrder(const ConditionSlot& left, const ConditionSlot& right, int32& order) noexcept {
    if (left.kind != right.kind) {
        return false;
    }

    switch (left.kind) {
    case ConditionSlotKind::Signed:
        order = left.integer < right.integer ? -1 : left.integer > right.integer ? 1 : 0;
        return true;
    case ConditionSlotKind::Unsigned:
        order = left.unsignedValue < right.unsignedValue   ? -1
                : left.unsignedValue > right.unsignedValue ? 1
                                                           : 0;
        return true;
    case ConditionSlotKind::Real:
        // NaN은 어느 비교도 참이 아니다(2는 순서 없음).
        order = left.real < right.real    ? -1
                : left.real > right.real  ? 1
                : left.real == right.real ? 0
                                          : 2;
        return true;
    default:
        return false;
    }
}

// 같음 비교(==)다. bool·숫자·enum·참조 null 비교만 받는다.
Result<bool> ConditionSame(const ConditionSlot& left, const ConditionSlot& right) noexcept {
    if (left.kind == ConditionSlotKind::Bool && right.kind == ConditionSlotKind::Bool) {
        return Result<bool>::Success(left.boolean == right.boolean);
    }

    if (left.kind == ConditionSlotKind::Null && right.kind == ConditionSlotKind::Reference) {
        return Result<bool>::Success(right.null);
    }

    if (left.kind == ConditionSlotKind::Reference && right.kind == ConditionSlotKind::Null) {
        return Result<bool>::Success(left.null);
    }

    int32 order = 0;
    if (!ConditionOrder(left, right, order)) {
        return Result<bool>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<bool>::Success(order == 0);
}

Result<bool> ConditionCompare(EditConditionOpCode code, const ConditionSlot& left,
                              const ConditionSlot& right) noexcept {
    if (code == EditConditionOpCode::Equal || code == EditConditionOpCode::NotEqual) {
        auto same = ConditionSame(left, right);
        if (!same) {
            return same;
        }

        return Result<bool>::Success(code == EditConditionOpCode::Equal ? same.Value()
                                                                        : !same.Value());
    }

    int32 order = 0;
    if (!ConditionOrder(left, right, order)) {
        return Result<bool>::Failure(ErrorCode::TypeMismatch);
    }

    switch (code) {
    case EditConditionOpCode::Less:
        return Result<bool>::Success(order == -1);
    case EditConditionOpCode::LessEqual:
        return Result<bool>::Success(order == -1 || order == 0);
    case EditConditionOpCode::Greater:
        return Result<bool>::Success(order == 1);
    case EditConditionOpCode::GreaterEqual:
        return Result<bool>::Success(order == 1 || order == 0);
    default:
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }
}

// 정수 칸의 비트다(Flags enum은 int64 칸 — 같은 비트 모양).
bool ConditionBits(const ConditionSlot& slot, uint64& bits) noexcept {
    if (slot.kind == ConditionSlotKind::Signed) {
        bits = static_cast<uint64>(slot.integer);
        return true;
    }

    if (slot.kind == ConditionSlotKind::Unsigned) {
        bits = slot.unsignedValue;
        return true;
    }

    return false;
}

// 주인 하나에서 program을 평가한다.
Result<bool> EvaluateConditionOwner(const EditConditionTarget& target,
                                    const EditConditionOwner& owner,
                                    const EditConditionProgram& program) noexcept {
    ConditionSlot stack[MaxEditConditionOps];
    usize depth = 0;
    const auto push = [&](const ConditionSlot& slot) noexcept {
        if (depth == MaxEditConditionOps) {
            return false;
        }

        stack[depth++] = slot;
        return true;
    };
    for (const EditConditionOp& op : program.ops) {
        ConditionSlot slot;
        switch (op.code) {
        case EditConditionOpCode::LoadField: {
            auto loaded = LoadConditionField(target, owner, op.field);
            if (!loaded) {
                return Result<bool>::Failure(loaded.Error());
            }

            slot = loaded.Value();
            break;
        }
        case EditConditionOpCode::CallFunction: {
            auto called = CallConditionFunction(target, owner, op);
            if (!called) {
                return Result<bool>::Failure(called.Error());
            }

            slot = called.Value();
            break;
        }
        case EditConditionOpCode::PushBool:
            slot = ConditionBool(op.boolean);
            break;
        case EditConditionOpCode::PushInt:
        case EditConditionOpCode::PushEnum:
            slot.kind = ConditionSlotKind::Signed;
            slot.integer = op.number.integer;
            break;
        case EditConditionOpCode::PushUInt:
            slot.kind = ConditionSlotKind::Unsigned;
            slot.unsignedValue = op.number.unsignedValue;
            break;
        case EditConditionOpCode::PushFloat:
            slot.kind = ConditionSlotKind::Real;
            slot.real = op.number.real;
            break;
        case EditConditionOpCode::PushNull:
            slot.kind = ConditionSlotKind::Null;
            break;
        case EditConditionOpCode::Not:
            if (depth < 1 || stack[depth - 1].kind != ConditionSlotKind::Bool) {
                return Result<bool>::Failure(ErrorCode::TypeMismatch);
            }

            stack[depth - 1].boolean = !stack[depth - 1].boolean;
            continue;
        default: {
            if (depth < 2) {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            const ConditionSlot right = stack[--depth];
            const ConditionSlot left = stack[--depth];
            bool value = false;
            if (op.code == EditConditionOpCode::And || op.code == EditConditionOpCode::Or) {
                if (left.kind != ConditionSlotKind::Bool || right.kind != ConditionSlotKind::Bool) {
                    return Result<bool>::Failure(ErrorCode::TypeMismatch);
                }

                value = op.code == EditConditionOpCode::And ? left.boolean && right.boolean
                                                            : left.boolean || right.boolean;
            } else if (op.code == EditConditionOpCode::BitTest) {
                uint64 leftBits = 0;
                uint64 rightBits = 0;
                if (!ConditionBits(left, leftBits) || !ConditionBits(right, rightBits)) {
                    return Result<bool>::Failure(ErrorCode::TypeMismatch);
                }

                value = (leftBits & rightBits) != 0;
            } else {
                auto compared = ConditionCompare(op.code, left, right);
                if (!compared) {
                    return Result<bool>::Failure(compared.Error());
                }

                value = compared.Value();
            }

            slot = ConditionBool(value);
            break;
        }
        }

        if (!push(slot)) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (depth != 1 || stack[0].kind != ConditionSlotKind::Bool) {
        return Result<bool>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<bool>::Success(stack[0].boolean);
}

Result<EditConditionResult> FailEditCondition(const EditConditionTarget& target,
                                              const EditConditionProgram& program,
                                              ErrorCode code) noexcept {
    if (FirstEditConditionFailure(target.field, program.ops.Data(), code)) {
        const StringView condition(program.text.Data(), program.text.Size());
        if (target.fieldPath.ByteCount() != 0) {
            Log::Error(LogEditCondition, "Edit condition '{Condition}' of {Field} failed: {Reason}",
                       condition, target.fieldPath, StringView(ErrorCodeName(code)));
        } else {
            Log::Error(
                LogEditCondition,
                "Edit condition '{Condition}' of field {Field} (type {Type}) failed: {Reason}",
                condition, target.field, target.ownerType, StringView(ErrorCodeName(code)));
        }
    }

    return Result<EditConditionResult>::Failure(code);
}

} // namespace

Result<EditConditionResult> EvaluateEditCondition(const EditConditionTarget& target,
                                                  const EditConditionProgram& program) noexcept {
    if (program.ops.Size() == 0) {
        return Result<EditConditionResult>::Success(EditConditionResult::True);
    }

    if (target.registry == nullptr || target.access == nullptr || target.types == nullptr ||
        target.allocator == nullptr || target.owners.Size() == 0) {
        return FailEditCondition(target, program, ErrorCode::InvalidArgument);
    }

    // 갈려도 끝까지 평가한다(뒤 대상의 실패를 놓치지 않는다).
    bool first = true;
    bool common = false;
    bool mixed = false;
    for (const EditConditionOwner& owner : target.owners) {
        auto value = EvaluateConditionOwner(target, owner, program);
        if (!value) {
            return FailEditCondition(target, program, value.Error());
        }

        if (first) {
            common = value.Value();
            first = false;
        } else if (common != value.Value()) {
            mixed = true;
        }
    }

    if (mixed) {
        return Result<EditConditionResult>::Success(EditConditionResult::Indeterminate);
    }

    return Result<EditConditionResult>::Success(common ? EditConditionResult::True
                                                       : EditConditionResult::False);
}

} // namespace rocks
#endif
