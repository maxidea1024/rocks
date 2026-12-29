#include "PlumeEmitterBindingPortIssues.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeAllocator.h"
#include "PlumeParticleReadChecks.h"
#include "PlumeParticleReadPortNames.h"

#include <Base/InitializerList.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Plume/EmitterPropertiesPort.generated.h>
#include <Plume/EmitterPropertiesPort.h>
#include <Plume/ParticleReadPort.generated.h>
#include <Plume/ParticleReadPort.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledExternalData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterBinding.h>
#include <Plume/PlumeEmitterBindingResolve.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>

// 이미터 결합 포트의 문제 수집과 고침이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절 — UE EmitterProperties·ParticleRead GetFeedback).
namespace rocks::detail {

namespace {

// 같은 모듈의 다른 파일과 unity 빌드에서 이름이 겹치지 않게 묶는다.
namespace binding_issues {

// 포트 결합의 사본이다(포트 Borrow를 쥔 채 다른 객체를 빌리지 않게).
struct BindingCopy {
    explicit BindingCopy(Allocator& allocator) noexcept : name(allocator) {
    }

    PlumeEmitterBindingMode mode = PlumeEmitterBindingMode::Other;
    String name;
};

template <class Port>
Result<void> ReadBinding(const PlumePortIssueContext& context, BindingCopy& out) noexcept {
    auto borrowed = context.registry.Resolve<Port>(context.access, context.port);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    out.mode = read.Value()->emitterBinding.mode;
    return out.name.TryAssign(read.Value()->emitterBinding.emitterName.View());
}

// 풀린 원천 slot이다. known이 거짓이면 판정할 수 없다(근원 없는 Self). slot −1은 못 풂이다.
struct SourceSlot {
    bool known = false;
    int32 slot = -1;
};

// 결합을 slot으로 푼다(9.23.3절): 근원이 있으면 결합 풀이(컴파일 결과 slot 번호), 없으면 Other만
// 시스템 slot 이름(ASCII 대소문자 무시 — 결합 풀이와 같은 비교)으로 본다(시스템 slot 번호).
// system은 null이 아니다. 고침 함수는 편집기가 바로 부르므로 문맥 검사(9.23.2절 — 근원이 있는데
// 컴파일 결과가 없거나 근원 번호가 범위 밖이면 InvalidArgument)를 여기서도 한다.
Result<SourceSlot> ResolveSourceSlot(const PlumePortIssueContext& context,
                                     const BindingCopy& binding) noexcept {
    if (context.source != PlumePortIssueNoSource) {
        if (context.compiled == nullptr || context.source >= context.compiled->portSources.Size()) {
            return Result<SourceSlot>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<SourceSlot>::Success(
            SourceSlot{true, PlumeResolveEmitterBinding(binding.mode, binding.name.View(),
                                                        *context.compiled, context.source)});
    }

    if (binding.mode != PlumeEmitterBindingMode::Other) {
        return Result<SourceSlot>::Success(SourceSlot{});
    }

    if (binding.name.IsEmpty()) {
        return Result<SourceSlot>::Success(SourceSlot{true, -1});
    }

    NamePool* names = context.registry.Names();
    if (names == nullptr) {
        return Result<SourceSlot>::Failure(ErrorCode::NotReady);
    }

    auto borrowed = context.registry.Resolve<PlumeSystem>(context.access, context.system);
    if (!borrowed) {
        return Result<SourceSlot>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<SourceSlot>::Failure(read.Error());
    }

    const PlumeSystem& system = *read.Value();
    for (usize index = 0; index < system.emitters.Size(); ++index) {
        auto lease = names->Acquire(system.emitters[index].name);
        if (!lease) {
            return Result<SourceSlot>::Failure(lease.Error());
        }

        if (EqualsIgnoringAsciiCase(lease.Value().View(), binding.name.View())) {
            return Result<SourceSlot>::Success(SourceSlot{true, static_cast<int32>(index)});
        }
    }

    return Result<SourceSlot>::Success(SourceSlot{true, -1});
}

// 시스템 slot이 고른 이미터 판이다(PlumeSlotEmitterVersionId). 근원이 있으면 slot은 컴파일 결과
// 번호라 그 자리 시스템 slot의 id가 컴파일 결과 이미터 id와 같아야 한다(컴파일 뒤 slot을 넣거나
// 옮기면 다른 이미터를 보지 않게 — 9.23.3절 3). 범위 밖·id 다름·판 없음은 NotFound다.
Result<ObjectHandle> SlotVersion(const PlumePortIssueContext& context, int32 slot) noexcept {
    auto systemBorrow = context.registry.Resolve<PlumeSystem>(context.access, context.system);
    if (!systemBorrow) {
        return Result<ObjectHandle>::Failure(systemBorrow.Error());
    }

    auto system = systemBorrow.Value().Get();
    if (!system) {
        return Result<ObjectHandle>::Failure(system.Error());
    }

    if (slot < 0 || static_cast<usize>(slot) >= system.Value()->emitters.Size()) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    const PlumeEmitterSlot& entry = system.Value()->emitters[static_cast<usize>(slot)];
    if (context.source != PlumePortIssueNoSource &&
        (static_cast<usize>(slot) >= context.compiled->emitters.Size() ||
         context.compiled->emitters[static_cast<usize>(slot)].id != entry.id)) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    if (entry.emitter.Handle().IsNull()) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    auto emitterBorrow =
        context.registry.Resolve<PlumeEmitter>(context.access, entry.emitter.Handle());
    if (!emitterBorrow) {
        return Result<ObjectHandle>::Failure(emitterBorrow.Error());
    }

    auto emitter = emitterBorrow.Value().Get();
    if (!emitter) {
        return Result<ObjectHandle>::Failure(emitter.Error());
    }

    const Guid wanted = PlumeSlotEmitterVersionId(entry, *emitter.Value());
    for (usize index = 0; index < emitter.Value()->versions.Size(); ++index) {
        const ObjectHandle version = emitter.Value()->versions[index];
        if (version.IsNull()) {
            continue;
        }

        auto versionBorrow = context.registry.Resolve<PlumeEmitterVersion>(context.access, version);
        if (!versionBorrow) {
            return Result<ObjectHandle>::Failure(versionBorrow.Error());
        }

        auto data = versionBorrow.Value().Get();
        if (!data) {
            return Result<ObjectHandle>::Failure(data.Error());
        }

        if (data.Value()->version.id == wanted) {
            return Result<ObjectHandle>::Success(version);
        }
    }

    return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
}

// (kind, detail)가 out[start..]에 없으면 더한다(UE AddUnique).
Result<void> AddUnique(Array<PlumePortIssue>& out, usize start, uint32 kind,
                       StringView detail) noexcept {
    for (usize index = start; index < out.Size(); ++index) {
        if (out[index].kind == kind && out[index].detail.View() == detail) {
            return Result<void>::Success();
        }
    }

    auto added = out.TryEmplaceBack(out.GetAllocator());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    added.Value()->kind = kind;
    if (auto assigned = added.Value()->detail.TryAssign(detail); !assigned) {
        (void)out.TryPopBack();
        return assigned;
    }

    return Result<void>::Success();
}

// "속성", "함수" 글이다(속성 두 종류의 detail).
Result<void> AttributeDetail(String& out, StringView attribute, StringView function) noexcept {
    for (const StringView part :
         {StringView("\""), attribute, StringView("\", \""), function, StringView("\"")}) {
        if (auto appended = out.TryAppend(part); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 선언의 Attribute specifier 값이다(없으면 거짓 — UE FunctionSpecifiers.Find).
bool AttributeOf(const PlumeCompiledExternalData& external, StringView& out) noexcept {
    for (const PlumeCompiledSpecifierData& specifier : external.specifiers) {
        if (specifier.key.View() == plume_particle_read_port::AttributeSpecifier) {
            out = specifier.value.View();
            return true;
        }
    }

    return false;
}

// 속성 항목(9.23.3절 ParticleRead 2)과 영속 ID 함수 사용을 본다.
Result<void> CheckDeclarations(const PlumePortIssueContext& context, int32 slot,
                               Array<PlumePortIssue>& out, usize start,
                               bool& needsPersistentIds) noexcept {
    const PlumeCompiledSystemData& compiled = *context.compiled;
    const PlumeCompiledEmitterData& emitter = compiled.emitters[static_cast<usize>(slot)];
    for (int32 script = 0;; ++script) {
        const PlumeCompiledScriptData* data = PlumeCompiledScriptAt(compiled, script);
        if (data == nullptr) {
            return Result<void>::Success();
        }

        for (const PlumeCompiledExternalData& external : data->externals) {
            if (external.port >= data->ports.Size() ||
                data->ports[external.port].source != context.source) {
                continue;
            }

            const StringView function = external.function.View();
            needsPersistentIds = needsPersistentIds || ParticleReadNeedsPersistentIds(function);
            StringView attribute;
            if (!emitter.enabled || !AttributeOf(external, attribute)) {
                continue;
            }

            auto state = ParticleReadCheckAttribute(out.GetAllocator(), function, attribute,
                                                    emitter.particleLayout);
            if (!state) {
                return Result<void>::Failure(state.Error());
            }

            const ParticleReadAttributeState value = state.Value();
            if (value != ParticleReadAttributeState::TypeMismatch &&
                value != ParticleReadAttributeState::Missing) {
                continue;
            }

            String detail(out.GetAllocator());
            if (auto made = AttributeDetail(detail, attribute, function); !made) {
                return made;
            }

            const PlumeParticleReadIssueKind kind =
                value == ParticleReadAttributeState::TypeMismatch
                    ? PlumeParticleReadIssueKind::AttributeTypeMismatch
                    : PlumeParticleReadIssueKind::AttributeMissing;
            if (auto added = AddUnique(out, start, static_cast<uint32>(kind), detail.View());
                !added) {
                return added;
            }
        }
    }
}

} // namespace binding_issues

} // namespace

Result<void> CollectEmitterPropertiesPortIssues(const PlumePortIssueContext& context,
                                                Array<PlumePortIssue>& out) noexcept {
    using namespace binding_issues;
    if (context.system.IsNull()) {
        return Result<void>::Success();
    }

    BindingCopy binding(out.GetAllocator());
    if (auto read = ReadBinding<EmitterPropertiesPort>(context, binding); !read) {
        return read;
    }

    // UE는 Other만 본다(Self는 보지 않는다).
    if (binding.mode != PlumeEmitterBindingMode::Other) {
        return Result<void>::Success();
    }

    auto resolved = ResolveSourceSlot(context, binding);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    if (!resolved.Value().known || resolved.Value().slot >= 0) {
        return Result<void>::Success();
    }

    return AddUnique(out, out.Size(),
                     static_cast<uint32>(PlumeEmitterPropertiesIssueKind::SourceEmitterNotFound),
                     binding.name.View());
}

Result<void> CollectParticleReadPortIssues(const PlumePortIssueContext& context,
                                           Array<PlumePortIssue>& out) noexcept {
    using namespace binding_issues;
    if (context.system.IsNull()) {
        return Result<void>::Success();
    }

    BindingCopy binding(out.GetAllocator());
    if (auto read = ReadBinding<ParticleReadPort>(context, binding); !read) {
        return read;
    }

    auto resolved = ResolveSourceSlot(context, binding);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    // 근원 없는 Self는 풀 수 없다(9.23.3절 1).
    if (!resolved.Value().known) {
        return Result<void>::Success();
    }

    const usize start = out.Size();
    const int32 slot = resolved.Value().slot;
    if (slot < 0) {
        const StringView name = binding.mode == PlumeEmitterBindingMode::Self ? StringView("Self")
                                                                              : binding.name.View();
        return AddUnique(out, start,
                         static_cast<uint32>(PlumeParticleReadIssueKind::SourceEmitterNotFound),
                         name);
    }

    if (context.source == PlumePortIssueNoSource) {
        return Result<void>::Success();
    }

    bool needsPersistentIds = false;
    if (auto checked = CheckDeclarations(context, slot, out, start, needsPersistentIds); !checked) {
        return checked;
    }

    if (!needsPersistentIds) {
        return Result<void>::Success();
    }

    auto version = SlotVersion(context, slot);
    if (!version) {
        // 시스템 slot이 그 사이 바뀌었으면(컴파일 결과보다 새 데이터 — 넣기·옮기기·지우기) 판정할
        // 판이 없다. 다시 컴파일하면 판정된다.
        return version.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                      : Result<void>::Failure(version.Error());
    }

    auto borrowed = context.registry.Resolve<PlumeEmitterVersion>(context.access, version.Value());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (read.Value()->persistentIds) {
        return Result<void>::Success();
    }

    return AddUnique(out, start,
                     static_cast<uint32>(PlumeParticleReadIssueKind::NeedsPersistentIds),
                     context.compiled->emitters[static_cast<usize>(slot)].name.View());
}

Result<void> FixParticleReadPersistentIds(const PlumePortIssueContext& context,
                                          const PlumePortIssue&) noexcept {
    using namespace binding_issues;
    if (context.system.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    BindingCopy binding(PlumeAllocator());
    if (auto read = ReadBinding<ParticleReadPort>(context, binding); !read) {
        return read;
    }

    auto resolved = ResolveSourceSlot(context, binding);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    if (!resolved.Value().known || resolved.Value().slot < 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto version = SlotVersion(context, resolved.Value().slot);
    if (!version) {
        return Result<void>::Failure(version.Error());
    }

    auto borrowed =
        context.registry.ResolveForWrite<PlumeEmitterVersion>(context.access, version.Value());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto write = borrowed.Value().Get();
    if (!write) {
        return Result<void>::Failure(write.Error());
    }

    write.Value()->persistentIds = true;
    return Result<void>::Success();
}

} // namespace rocks::detail

#endif
