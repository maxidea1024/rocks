#include "AbilityText.h"

#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeSet.generated.h>
#include <Abilities/AttributeSet.h>
#include <Abilities/CheckAttributeDefaults.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

namespace rocks {

namespace {

// 문제를 적고 InvalidArgument로 실패한다. 적지 못하면 그 오류다.
template <class... Args>
Result<void> RejectDefaults(StringBuilderBase& problem, StringView format,
                            const Args&... args) noexcept {
    if (auto written = problem.TryAppendFormat(format, args...); !written) {
        return written;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> CheckDefaultsEntry(ObjectRegistry& registry, usize index,
                                const AttributeSetEntry& entry,
                                StringBuilderBase& problem) noexcept {
    if (entry.set.IsNull()) {
        return RejectDefaults(problem, "attribute defaults entry {} has no attribute set class",
                              index);
    }

    const auto type =
        registry.Types().AcquireDerivedClass(entry.set.Id(), ObjectTypeIdOf<AttributeSet>());
    if (!type) {
        switch (type.Error()) {
        case ErrorCode::NotFound:
            return RejectDefaults(
                problem, "attribute defaults entry {} names a class that does not exist", index);
        case ErrorCode::InvalidArgument:
            return RejectDefaults(
                problem, "attribute defaults entry {} names a class that is not an attribute set",
                index);
        default:
            return Result<void>::Failure(type.Error());
        }
    }

    const TypeLease& set = type.Value();
    const StringView setName = detail::ShortTypeName(set.Name());
    if (entry.initial.IsEmpty()) {
        return RejectDefaults(problem, "attribute defaults entry {} ({}) has no initial values",
                              index, setName);
    }

    NamePool* const names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (const AttributeInitial& initial : entry.initial) {
        const auto name = names->Acquire(initial.attribute);
        const StringView attribute = name ? name.Value().View() : StringView();
        if (!AttributeKey::Find(set.Schema(), attribute).IsValid()) {
            return RejectDefaults(problem, "attribute defaults entry {}: {} has no attribute '{}'",
                                  index, setName, attribute);
        }

        if (!math::IsFinite(initial.value)) {
            return RejectDefaults(
                problem, "attribute defaults entry {}: the value of {}.{} is not a finite number",
                index, setName, attribute);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CheckAttributeDefaults(ObjectRegistry& registry, Span<const AttributeSetEntry> entries,
                                    StringBuilderBase& problem) noexcept {
    for (usize index = 0; index < entries.Size(); ++index) {
        if (auto checked = CheckDefaultsEntry(registry, index, entries[index], problem); !checked) {
            return checked;
        }

        for (usize before = 0; before < index; ++before) {
            if (entries[before].set == entries[index].set) {
                return RejectDefaults(problem,
                                      "attribute defaults entries {} and {} name the same class",
                                      before, index);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
