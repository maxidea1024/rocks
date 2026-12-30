#include "PlumeAllocator.h"
#include "PlumeParticleReadPortRuntime.h"

#include <Core/Move.h>
#include <Plume/ParticleReadPort.h>
#include <Plume/PlumeEmitterBindingResolve.h>

// ParticleRead 포트다(Docs/Design/Plume/09-DataPorts/09.16-Pu8f5ParticleRead.ko.md 9.16.1절).
namespace rocks {

namespace {

// Other 결합의 이름을 out 뒤에 더한다(이름이 비거나 Self면 아무것도 하지 않는다).
Result<void> AppendOtherName(const PlumeEmitterBinding& binding, Array<String>& out) noexcept {
    if (binding.mode != PlumeEmitterBindingMode::Other || binding.emitterName.IsEmpty()) {
        return Result<void>::Success();
    }

    String name(out.GetAllocator());
    if (auto assigned = name.TryAssign(binding.emitterName.View()); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(name));
}

} // namespace

ParticleReadPort::ParticleReadPort(Allocator& allocator) noexcept
    : PlumeDataPort(allocator), emitterBinding(allocator) {
}

bool ParticleReadPort::Equals(const PlumeDataPort& other) const noexcept {
    return PlumeSameEmitterBinding(static_cast<const ParticleReadPort&>(other).emitterBinding,
                                   emitterBinding);
}

Result<void> ParticleReadPort::CopyToInternal(const PlumePortCopyTarget& target,
                                              PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& port = static_cast<ParticleReadPort&>(destination);
    if (auto assigned =
            port.emitterBinding.emitterName.TryAssign(emitterBinding.emitterName.View());
        !assigned) {
        return assigned;
    }

    port.emitterBinding.mode = emitterBinding.mode;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
ParticleReadPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    String name(detail::PlumeAllocator());
    if (auto assigned = name.TryAssign(emitterBinding.emitterName.View()); !assigned) {
        return RuntimeResult::Failure(assigned.Error());
    }

    Allocator& allocator = detail::PlumeAllocator();
    auto made = UniquePtr<PlumeParticleReadPortRuntime>::TryMake(allocator, allocator,
                                                                 emitterBinding.mode, Move(name));
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

Result<void> ParticleReadPort::EmitterDependencies(Array<String>& out) const noexcept {
    return AppendOtherName(emitterBinding, out);
}

Result<void> ParticleReadPort::ReadsEmitterAttributes(PlumePortAttributeReads& out) const noexcept {
    if (emitterBinding.mode == PlumeEmitterBindingMode::Self) {
        out.owner = true;
        return Result<void>::Success();
    }

    return AppendOtherName(emitterBinding, out.emitters);
}

} // namespace rocks
