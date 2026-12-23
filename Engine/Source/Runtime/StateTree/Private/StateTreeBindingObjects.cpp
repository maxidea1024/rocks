#include "StateTreeBindingCompiler.h"
#include "StateTreeLog.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

// 객체의 멤버로 들어가는 binding 소스다(UE FPropertyBindingPath의 객체 indirection — Docs/Design/
// StateTree 12.10절). 경로를 객체 참조에서 끊어 객체마다 단계 하나를 만든다.
namespace rocks {

namespace {

// 객체 단계 pool 상한이다(StateTreePropertyCopy::objectHopsBegin이 uint16).
constexpr usize StateTreeMaxObjectHops = NumericLimits<uint16>::Max();

bool IsObjectReferenceKind(ValueKind kind) noexcept {
    return kind == ValueKind::ObjectReference || kind == ValueKind::WeakObjectReference ||
           kind == ValueKind::SoftObjectReference;
}

} // namespace

Result<bool> StateTreeBindingCompiler::ResolveSource(const BindingInput& binding, Side& side,
                                                     Source& info) noexcept {
    using Resolved = Result<bool>;
    if (!ConvertPath(binding.sourceSegments, info.value, side)) {
        return Resolved::Success(false);
    }

    side.objectHopsBegin = template_.objectHops_.Size();
    bool inObject = side.object;
    side.object = false;
    StateTreeObjectHop hop;
    // side.steps가 시작하는 세그먼트다.
    usize begin = 0;
    for (;;) {
        // 뒤가 더 있는 첫 객체 참조를 찾는다.
        usize count = 0;
        for (usize size = 1; size < side.stepCount && count == 0; ++size) {
            if (auto resolved = ResolvePrefix(side, inObject, size, nullptr); !resolved) {
                if (resolved.Error() == ErrorCode::OutOfMemory) {
                    return Resolved::Failure(resolved.Error());
                }

                // 아래에서 전체 경로를 풀며 사유를 알린다.
                break;
            }

            count = IsObjectReferenceKind(side.location.Kind()) ? size : 0;
        }

        const bool last = count == 0;
        if (last) {
            PropertyPathFailure failure;
            auto resolved = ResolvePrefix(side, inObject, side.stepCount, &failure);
            if (!resolved) {
                const String text = inObject ? SideText(info.name.View(), side) : PathText(side);
                return ReportUnresolved(text.View(), resolved.Error(), failure.reason);
            }
        }

        if (inObject) {
            hop.classType = side.root.Id();
            hop.field = side.steps[0].fieldId;
            hop.shape = ObjectFieldShape::Of(side.root, side.root.FieldIndex(hop.field));
            auto appended = AppendObjectHop(side, hop);
            if (!appended || !appended.Value()) {
                return appended;
            }
        } else if (info.IsEvent()) {
            auto known = CheckEventPayload(side, info);
            if (!known || !known.Value()) {
                return known;
            }
        }

        if (last) {
            return Resolved::Success(true);
        }

        hop = StateTreeObjectHop{};
        hop.reference = side.location.Kind();
        hop.slotAccess = side.location.SlotAccess();
        auto stepped = AppendSteps(side.location.Steps(), hop.stepsBegin, hop.stepsCount);
        if (!stepped || !stepped.Value()) {
            return stepped;
        }

        // 진단의 소스 이름에 지나온 경로를 잇는다.
        const usize left = side.stepCount - count;
        side.stepCount = count;
        info.name = SideText(info.name.View(), side);
        begin += count;
        TypeLease next;
        auto opened = OpenReferencedClass(side.location.TargetType(),
                                          binding.sourceSegments[begin - 1].instancedType,
                                          info.name.View(), next);
        if (!opened || !opened.Value()) {
            return opened;
        }

        auto held = HoldTypes(side);
        if (!held) {
            return Resolved::Failure(held.Error());
        }

        // 객체 안의 담긴 형식은 기본값으로 알 수 없어 세그먼트에 적힌 것을 쓴다.
        for (usize index = 0; index < left; ++index) {
            side.steps[index] = side.steps[count + index];
            side.instanced[index] = binding.sourceSegments[begin + index].instancedType;
        }

        side.stepCount = left;
        side.root = Move(next);
        inObject = true;
    }
}

Result<void> StateTreeBindingCompiler::ResolvePrefix(Side& side, bool inObject, usize count,
                                                     PropertyPathFailure* failure) noexcept {
    const PropertyPath path{Span<const PathStep>(side.steps, count)};
    const Span<const TypeId> instanced(side.instanced, count);
    return inObject
               ? ResolveObjectValueLocation(compiler_.assets_, compiler_.access_, side.root, path,
                                            instanced, side.location, failure)
               : ResolveValueLocation(types_, side.root, path, instanced, side.location, failure);
}

Result<bool> StateTreeBindingCompiler::OpenReferencedClass(TypeId target, TypeId instanced,
                                                           StringView reference,
                                                           TypeLease& type) noexcept {
    using Opened = Result<bool>;
    const TypeId wanted = instanced != TypeId{} ? instanced : target;
    ErrorCode code = ErrorCode::TypeMismatch;
    if (wanted != TypeId{} && StateTreeCopyRules::ReferenceDerives(types_, wanted, target)) {
        auto acquired = types_.Acquire(wanted);
        if (acquired && acquired.Value().Kind() == TypeKind::Class) {
            type = Move(acquired.Value());
            return Opened::Success(true);
        }

        if (!acquired) {
            code = acquired.Error();
        }
    }

    if (code == ErrorCode::OutOfMemory) {
        return Opened::Failure(code);
    }

    Log::Error(LogStateTree,
               "State Tree ({Asset}) {Owner}: binding can't continue into {Source} as class ({Id})",
               compiler_.AssetName(), target_.label.View(), reference, wanted);
    compiler_.Fail(code);
    return Opened::Success(false);
}

Result<bool> StateTreeBindingCompiler::AppendObjectHop(Side& side,
                                                       const StateTreeObjectHop& hop) noexcept {
    if (template_.objectHops_.Size() >= StateTreeMaxObjectHops) {
        ReportTooManyCopies();
        return Result<bool>::Success(false);
    }

    auto pushed = template_.objectHops_.TryPushBack(hop);
    if (!pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    ++side.objectHopsCount;
    template_.needsObjectAccess_ = true;
    return Result<bool>::Success(true);
}

bool StateTreeBindingCompiler::DecideObject(const Side& source, const Side& target,
                                            StateTreeCopyRules::Decision& decision) noexcept {
    if (!source.object &&
        (source.location.IsWholeValue() || source.location.Kind() != ValueKind::ObjectReference)) {
        return false;
    }

    const TypeId type = source.object ? source.root.Id() : source.location.TargetType();
    const ValueKind kind = target.location.Kind();
    const bool soft = kind == ValueKind::SoftObjectReference;
    if ((soft || kind == ValueKind::WeakObjectReference) &&
        StateTreeCopyRules::ReferenceDerives(types_, type, target.location.TargetType())) {
        decision.compatible = true;
        decision.kind = soft ? StateTreeCopyKind::ObjectSoft : StateTreeCopyKind::ObjectHandle;
        // Soft 참조는 객체의 경로를 물어 만든다.
        template_.needsObjectAccess_ |= soft;
    }

    return true;
}

} // namespace rocks
