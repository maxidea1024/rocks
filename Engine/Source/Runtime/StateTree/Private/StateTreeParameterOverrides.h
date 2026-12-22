#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/PropertyBag.h>
#include <Object/TypeRegistry.h>

namespace rocks {

// 부르는 에셋이나 Subtree의 매개변수 가운데 바꾼 것만 옮긴다(UE
// MigrateToNewBagInstanceWithOverrides — Docs/Design/StateTree 10.9절 SRD84·10.11절).
//
// 사용 예:
//   StateTreeParameterOverrides overrides(types, allocator);
//   if (auto kept = overrides.Keep(values, ids, &parameters); !kept) { return kept; }
//   if (auto moved = overrides.Apply(values, parameters); !moved) { return moved; }
//   for (const Guid& id : overrides.Skipped()) { ... }   // 맞지 않아 기본값으로 남은 것
class StateTreeParameterOverrides {
public:
    StateTreeParameterOverrides(TypeRegistry& types, Allocator& allocator) noexcept;

    // values에 ids가 가리킨 서술만 남긴다. target(있으면)에 없는 서술도 뺀다. property ref는 가리킬
    // 자리를 binding이 정하므로 빼고 References에 더하며, ref를 담은 struct는 HoldingReferences에
    // 더한다.
    Result<void> Keep(PropertyBag& values, Span<const Guid> ids,
                      const PropertyBag* target) noexcept;

    // values의 값을 parameters의 같은 id로 옮긴다. 형식이 맞지 않는 id는 Skipped에 더한다.
    Result<void> Apply(const PropertyBag& values, PropertyBag& parameters) noexcept;

    // defaults의 사본에 values의 값을 같은 id로 얹는다. 없거나 형식이 맞지 않아 얹지 못한 id는
    // skipped에 더한다. values는 Keep이 남긴 것이다.
    static Result<PropertyBag> Merge(const PropertyBag& values, const PropertyBag& defaults,
                                     Array<Guid>& skipped, Allocator& allocator) noexcept;

    Span<const Guid> Skipped() const noexcept {
        return skipped_.View();
    }

    // binding만 정할 수 있어 뺀 property ref 서술이다.
    Span<const Guid> References() const noexcept {
        return references_.View();
    }

    // 통째로 바꾸면 ref의 형식까지 바뀌므로 바꾸지 않은 struct 서술이다.
    Span<const Guid> HoldingReferences() const noexcept {
        return holding_.View();
    }

private:
    TypeRegistry& types_;
    Allocator& allocator_;
    Array<Guid> skipped_;
    Array<Guid> references_;
    Array<Guid> holding_;
};

} // namespace rocks
