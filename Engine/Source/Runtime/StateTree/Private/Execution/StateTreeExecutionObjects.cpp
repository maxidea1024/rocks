#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Object/ObjectFieldView.h>
#include <Object/SoftObjectRef.h>
#include <Object/ValueLocation.h>
#include <Object/ValueSlotAccess.h>
#include <Platform/Fatal.h>
#include <PropertyBinding/PropertyCopyValues.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>

// 객체의 멤버를 읽는 binding 복사다(Docs/Design/StateTree 12.10절).
namespace rocks {

namespace {

// 객체가 없거나 바라는 클래스가 아닌 오류인지다. 늘 있는 일이다(SRD127).
bool IsMissingObject(ErrorCode code) noexcept {
    return code == ErrorCode::StaleHandle || code == ErrorCode::Destroyed ||
           code == ErrorCode::TypeMismatch;
}

} // namespace

StateTreeCopyBatchResult StateTreeExecutionCore::CopyFromObject(uint32 index, void* sourceRoot,
                                                                ObjectHandle object,
                                                                void* target) noexcept {
    const StateTreePropertyCopy& copy = templ_->Copies()[index];
    // Start·Tick이 확인했다(CheckRequirements).
    const StateTreeObjectAccess* const objects = context_.objects_;
    if (objects == nullptr) {
        platform::Fatal("StateTree object binding has no object access");
    }

    // 다음 객체를 찾을 때까지 앞 필드를 빌려 둔다. 다시 열면 앞의 것은 닫힌다.
    ObjectFieldView view(data_.allocator_);
    void* value = sourceRoot;
    ErrorCode code = ErrorCode::None;
    for (const StateTreeObjectHop& hop :
         templ_->ObjectHops().Slice(copy.objectHopsBegin, copy.objectHopsCount)) {
        if (hop.reference != ValueKind::Opaque) {
            auto found = FindHopObject(hop, value);
            if (!found) {
                code = found.Error();
                break;
            }

            object = found.Value();
        }

        if (!objects->IsValid(object)) {
            code = ErrorCode::StaleHandle;
            break;
        }

        if (auto opened = objects->OpenField(view, object, hop.classType, hop.field, &hop.shape);
            !opened) {
            code = opened.Error();
            break;
        }

        // 소스로만 쓴다. 출력 binding은 컴파일이 막는다.
        value = const_cast<void*>(view.Value());
    }

    if (code == ErrorCode::None) {
        return CopyValue(index, value, ObjectHandle{}, target);
    }

    if (code == ErrorCode::OutOfMemory) {
        Log::Error(LogStateTree, "State Tree ({Asset}) copy {Index} failed: {Code}",
                   templ_->AssetName(), index, ErrorCodeName(code));
        RequestStop(StateTreeRunStatus::Failed);
        return StateTreeCopyBatchResult::Failed;
    }

    if (IsMissingObject(code)) {
        Log::Debug(LogStateTree, "State Tree ({Asset}) copy {Index} skipped: {Reason}",
                   templ_->AssetName(), index, ErrorCodeName(code));
    } else {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) copy {Index} could not read an object: {Code}",
                     templ_->AssetName(), index, ErrorCodeName(code));
    }

    return StateTreeCopyBatchResult::Skipped;
}

Result<ObjectHandle> StateTreeExecutionCore::FindHopObject(const StateTreeObjectHop& hop,
                                                           void* value) noexcept {
    using Found = Result<ObjectHandle>;
    const void* const reference =
        ResolveValueSteps(templ_->CopySteps().Slice(hop.stepsBegin, hop.stepsCount), value);
    if (reference == nullptr) {
        // 배열이 짧거나 담긴 형식이 다르다. 참조가 빈 것과 같다.
        return Found::Success(ObjectHandle{});
    }

    if (hop.reference == ValueKind::ObjectReference) {
        return Found::Success(PropertyCopyValues::ReadStrongHandle(reference));
    }

    if (hop.reference == ValueKind::WeakObjectReference) {
        if (hop.slotAccess == nullptr) {
            // 모든 T의 배치가 같다.
            return Found::Success(static_cast<const WeakObjectRef<>*>(reference)->Handle());
        }

        WeakObjectRef<> weak;
        auto loaded = hop.slotAccess->load(reference, &weak);
        return loaded ? Found::Success(weak.Handle()) : Found::Failure(loaded.Error());
    }

    if (hop.slotAccess == nullptr) {
        return context_.objects_->FindLoaded(*static_cast<const SoftObjectRef<>*>(reference));
    }

    SoftObjectRef<> soft(data_.allocator_);
    auto loaded = hop.slotAccess->load(reference, &soft);
    return loaded ? context_.objects_->FindLoaded(soft) : Found::Failure(loaded.Error());
}

Result<void> StateTreeExecutionCore::WriteSoftReference(const PropertyCopyEnd& to, void* softValue,
                                                        ObjectHandle object) noexcept {
    SoftObjectRef<> soft(data_.allocator_);
    auto made = context_.objects_->MakeSoftReference(object, soft);
    if (!made) {
        return made;
    }

    return to.slotAccess != nullptr ? to.slotAccess->store(softValue, &soft)
                                    : static_cast<SoftObjectRef<>*>(softValue)->TryAssign(soft);
}

} // namespace rocks
