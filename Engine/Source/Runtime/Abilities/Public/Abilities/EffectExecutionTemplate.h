#pragma once

#include <Abilities/EffectCaptureModifierTemplate.h>
#include <Abilities/EffectLinkTemplate.h>
#include <Abilities/EffectRuntimeExecution.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks {

// EffectExecutionEntry의 실행 값이다(Docs/Design/Abilities 5.6절).
struct EffectExecutionTemplate {
    explicit EffectExecutionTemplate(Allocator& allocator) noexcept
        : captureModifiers(allocator), links(allocator) {
    }

    // null이면 실행할 때마다 links를 건다.
    UniquePtr<EffectRuntimeExecution> execution;
    Array<EffectCaptureModifierTemplate> captureModifiers;
    Array<EffectLinkTemplate> links;
};

} // namespace rocks
