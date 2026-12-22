#include "StateTreeCompilerInternal.h"
#include "StateTreeLog.h"

#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <StateTree/StateTreeSchema.generated.h>

// StateTree 컴파일의 스키마·문맥 data·외부 data 연결이다(UE FStateTreeCompiler 0단계·
// FStateTreeLinker::LinkExternalData·UStateTree::Link — Docs/Design/StateTree 6.2–6.4절).
namespace rocks {

namespace {

// 이름 없는 문맥 data의 로그 이름이다(이름 Error는 따로 낸다).
constexpr StringView StateTreeUnnamedContextDataLabel = "(unnamed context data)";

} // namespace

Result<StateTreeExternalDataHandle>
StateTreeLinker::LinkExternalData(TypeId type,
                                  StateTreeExternalDataRequirement requirement) noexcept {
    return compiler_.LinkExternalData(type, requirement);
}

// 스키마 없음이 컴파일 첫 검사다(UE :485-489 — 6.2절).
Result<void> StateTreeCompiler::OpenSchema() noexcept {
    const ObjectHandle handle = tree_.object->schema.Handle();
    if (handle.IsNull()) {
        Log::Error(LogStateTree, "State Tree ({Asset}) has no schema", AssetName());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto opened = Open<StateTreeSchema>(handle);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    schema_ = Move(opened.Value());
    template_->schemaType_ = schema_.object->GetType().Id();
    template_->scheduledTickAllowed_ = schema_.object->IsScheduledTickAllowed();
    template_->stateSelectionRules_ = schema_.object->StateSelectionRules();
    return Result<void>::Success();
}

Result<TypeLease> StateTreeCompiler::AcquireDataType(TypeId type) noexcept {
    TypeRegistry& types = assets_.Types();
    // 클래스 → struct → interface 순으로 연다. 셋 다 종류가 다르면 남은 종류는 enum이다.
    auto asClass = types.Acquire(type);
    if (asClass || asClass.Error() != ErrorCode::TypeMismatch) {
        return asClass;
    }

    auto asStruct = types.AcquireValueType(type, TypeKind::Struct);
    if (asStruct || asStruct.Error() != ErrorCode::TypeMismatch) {
        return asStruct;
    }

    return types.AcquireValueType(type, TypeKind::Interface);
}

void StateTreeCompiler::LogDataLimit() const noexcept {
    Log::Error(LogStateTree, "State Tree ({Asset}) has more than {Limit} context and external data",
               AssetName(), StateTreeMaxDataViews);
}

void StateTreeCompiler::ReportDataLimit() noexcept {
    LogDataLimit();
    Fail(ErrorCode::CapacityExceeded);
}

// 스키마 서술 순서대로 번호를 준다(UE :534-570 — 6.3절). 잘못된 서술도 자리를 지켜 번호가 서술
// 순서와 같다(Error가 있으면 컴파일이 실패한다).
Result<void> StateTreeCompiler::CreateContextData() noexcept {
    const Span<const StateTreeExternalDataDesc> descs = schema_.object->ContextDataDescs();
    if (descs.Size() > StateTreeMaxDataViews) {
        ReportDataLimit();
        return EndStage();
    }

    Array<StateTreeDataDesc>& out = template_->contextDataDescs_;
    auto reserved = out.TryReserve(descs.Size());
    if (!reserved) {
        return reserved;
    }

    auto reservedTexts = contextDataTexts_.TryReserve(descs.Size());
    if (!reservedTexts) {
        return reservedTexts;
    }

    auto reservedIds = contextDataIds_.TryReserve(descs.Size());
    if (!reservedIds) {
        return reservedIds;
    }

    for (usize index = 0; index < descs.Size(); ++index) {
        const StateTreeExternalDataDesc& desc = descs[index];
        const StringView label = desc.name.IsEmpty() ? StateTreeUnnamedContextDataLabel : desc.name;
        if (desc.name.IsEmpty()) {
            Log::Error(LogStateTree, "State Tree ({Asset}) context data has an empty name",
                       AssetName());
            Fail(ErrorCode::InvalidArgument);
        } else {
            for (usize before = 0; before < index; ++before) {
                if (descs[before].name == desc.name) {
                    Log::Error(LogStateTree,
                               "State Tree ({Asset}) context data name {Name} is used twice",
                               AssetName(), desc.name);
                    Fail(ErrorCode::InvalidArgument);
                    break;
                }
            }
        }

        StateTreeDataDesc made;
        made.type = desc.type;
        made.id = desc.id;
        made.requirement = desc.requirement;
        made.handle =
            StateTreeDataHandle{StateTreeDataSourceType::ContextData, static_cast<uint16>(index),
                                StateTreeStateHandle::Invalid()};
        if (desc.type == TypeId{}) {
            Log::Error(LogStateTree, "State Tree ({Asset}) context data ({Name}) has no type",
                       AssetName(), label);
            Fail(ErrorCode::InvalidArgument);
        } else {
            auto type = AcquireDataType(desc.type);
            if (type) {
                made.kind = type.Value().Kind();
            } else if (type.Error() == ErrorCode::NotFound) {
                Log::Error(LogStateTree,
                           "State Tree ({Asset}) context data ({Name}) type {Type} is not "
                           "registered",
                           AssetName(), label, desc.type);
                Fail(ErrorCode::NotFound);
            } else if (type.Error() == ErrorCode::TypeMismatch) {
                Log::Error(LogStateTree,
                           "State Tree ({Asset}) context data ({Name}) type {Type} is not a class, "
                           "interface or struct",
                           AssetName(), label, desc.type);
                Fail(ErrorCode::TypeMismatch);
            } else {
                Log::Error(LogStateTree,
                           "State Tree ({Asset}) context data ({Name}) type {Type} can't be "
                           "acquired ({Code})",
                           AssetName(), label, desc.type, ErrorCodeName(type.Error()));
                return Result<void>::Failure(type.Error());
            }
        }

        // 이름 글자는 template 글자 테이블로 옮기고 view는 끝에 확정한다(FinishNodeNames).
        NodeText text;
        text.begin = static_cast<uint32>(template_->text_.ByteCount());
        auto appended = template_->text_.TryAppend(desc.name);
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }

        text.size = static_cast<uint32>(template_->text_.ByteCount()) - text.begin;
        auto pushedText = contextDataTexts_.TryPushBack(text);
        if (!pushedText) {
            return pushedText;
        }

        auto pushedId = contextDataIds_.TryPushBack(
            StateTreeTemplate::IdEntry{desc.id, static_cast<uint16>(index)});
        if (!pushedId) {
            return pushedId;
        }

        auto pushed = out.TryPushBack(made);
        if (!pushed) {
            return pushed;
        }
    }

    return EndStage();
}

Result<StateTreeExternalDataHandle> StateTreeCompiler::FailLink(ErrorCode code,
                                                                bool fatal) noexcept {
    ++linker_.failures_;
    if (linkError_ == ErrorCode::None) {
        linkError_ = code;
    }

    if (fatal && linkFatal_ == ErrorCode::None) {
        linkFatal_ = code;
    }

    return Result<StateTreeExternalDataHandle>::Failure(code);
}

// UE FStateTreeLinker::LinkExternalData 순서다(6.4절): 형식 → 스키마 허용 → 같은 서술 → 상한.
// 실패는 Error 로그와 실패 수만 남긴다 — 판정(Fail)은 노드·스키마 단위로 컴파일이 한다.
Result<StateTreeExternalDataHandle>
StateTreeCompiler::LinkExternalData(TypeId type,
                                    StateTreeExternalDataRequirement requirement) noexcept {
    using Linked = Result<StateTreeExternalDataHandle>;
    auto lease = AcquireDataType(type);
    if (!lease) {
        if (lease.Error() == ErrorCode::NotFound) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) external data type {Type} is not registered",
                       AssetName(), type);
        } else if (lease.Error() == ErrorCode::TypeMismatch) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) external data type {Type} is not a class, interface "
                       "or struct",
                       AssetName(), type);
        } else {
            // 이어 갈 수 없는 오류다(문맥 data와 같다 — 컴파일이 노드 뒤 바로 실패한다).
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) external data type {Type} can't be acquired ({Code})",
                       AssetName(), type, ErrorCodeName(lease.Error()));
            return FailLink(lease.Error(), true);
        }

        return FailLink(lease.Error());
    }

    if (!schema_.object->IsExternalItemAllowed(lease.Value())) {
        const TypeLease schemaType = schema_.object->GetType();
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) External data of type '{Type}' used by current node is "
                   "not allowed by schema '{Schema}' (i.e. rejected by IsExternalItemAllowed)",
                   AssetName(), lease.Value().Name(), schemaType.Name());
        return FailLink(ErrorCode::InvalidArgument);
    }

    Array<StateTreeDataDesc>& descs = template_->externalDataDescs_;
    usize index = 0;
    while (index < descs.Size() &&
           (descs[index].type != type || descs[index].requirement != requirement)) {
        ++index;
    }

    if (index == descs.Size()) {
        if (template_->contextDataDescs_.Size() + descs.Size() >= StateTreeMaxDataViews) {
            LogDataLimit();
            return FailLink(ErrorCode::CapacityExceeded);
        }

        StateTreeDataDesc made;
        made.type = type;
        made.kind = lease.Value().Kind();
        made.requirement = requirement;
        made.handle =
            StateTreeDataHandle{StateTreeDataSourceType::ExternalData, static_cast<uint16>(index),
                                StateTreeStateHandle::Invalid()};
        auto pushed = descs.TryPushBack(made);
        if (!pushed) {
            return FailLink(pushed.Error(), true);
        }
    }

    StateTreeExternalDataHandle handle;
    handle.data = descs[index].handle;
    handle.type = type;
    handle.requirement = requirement;
    return Linked::Success(handle);
}

// 모든 노드 뒤 스키마 연결이다(UE UStateTree::Link — 노드 → 스키마 순, 6.4절). 받은 handle은
// 스키마가 저장하지 않는다(const) — 서술을 template에 넣어 수집을 강제하는 몫이다.
Result<void> StateTreeCompiler::LinkSchema() noexcept {
    const uint32 failuresBefore = linker_.failures_;
    linkError_ = ErrorCode::None;
    auto linked = schema_.object->Link(linker_);
    if (linkFatal_ != ErrorCode::None) {
        return Result<void>::Failure(linkFatal_);
    }

    if (!linked || linker_.failures_ != failuresBefore) {
        Log::Error(LogStateTree, "State Tree ({Asset}) schema failed to resolve its references",
                   AssetName());
        Fail(linkError_ != ErrorCode::None ? linkError_ : linked.Error());
    }

    return EndStage();
}

} // namespace rocks
