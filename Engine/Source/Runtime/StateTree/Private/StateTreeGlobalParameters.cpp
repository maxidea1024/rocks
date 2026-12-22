#include "StateTreeLog.h"
#include "StateTreeParameterOverrides.h"

#include <Core/Containers/Array.h>
#include <StateTree/StateTreeGlobalParameters.h>
#include <StateTree/StateTreeTemplate.h>

// 실행을 시작하는 쪽이 줄 전역 매개변수를 만든다(Docs/Design/StateTree 12.7절).
namespace rocks {

namespace {

// 바인딩만 정할 수 있는 서술이다.
void ReportReferences(const StateTreeTemplate& templ, Span<const Guid> ids) noexcept {
    for (const Guid& id : ids) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) parameter {Id} holds a property reference and can't be "
                     "overridden",
                     templ.AssetName(), id);
    }
}

void ReportSkipped(const StateTreeTemplate& templ, Span<const Guid> ids) noexcept {
    for (const Guid& id : ids) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) parameter {Id} does not match the given parameters. The "
                     "default value is used",
                     templ.AssetName(), id);
    }
}

} // namespace

Result<PropertyBag> MakeStateTreeGlobalParameters(TypeRegistry& types,
                                                  const StateTreeTemplate& templ,
                                                  const PropertyBag& values,
                                                  Span<const Guid> overrides,
                                                  Allocator& allocator) noexcept {
    auto kept = values.TryClone(allocator);
    if (!kept) {
        return kept;
    }

    StateTreeParameterOverrides selected(types, allocator);
    if (auto done = selected.Keep(kept.Value(), overrides, nullptr); !done) {
        return Result<PropertyBag>::Failure(done.Error());
    }

    Array<Guid> skipped(allocator);
    auto parameters = StateTreeParameterOverrides::Merge(kept.Value(), templ.DefaultParameters(),
                                                         skipped, allocator);
    if (parameters) {
        ReportReferences(templ, selected.References());
        ReportReferences(templ, selected.HoldingReferences());
        ReportSkipped(templ, selected.Skipped());
        ReportSkipped(templ, skipped.View());
    }

    return parameters;
}

} // namespace rocks
