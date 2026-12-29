#include "ExchangeRigNames.h"

#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::exchange_detail {

Result<Name> ExchangeRigNames::Add(const RigElementKey& source, StringView text) noexcept {
    String base(allocator_);
    if (auto assigned = base.TryAssign(text); !assigned) {
        return Result<Name>::Failure(assigned.Error());
    }

    if (auto replaced = base.TryReplace("/", "_"); !replaced) {
        return Result<Name>::Failure(replaced.Error());
    }

    auto name = pool_.TryIntern(base.View());
    if (!name) {
        return name;
    }

    const RigElementKey first{source.kind, name.Value()};
    auto outcome = used_.Add(first);
    StringBuilder<128> numbered(allocator_);
    while (outcome && outcome.Value() != InsertOutcome::Inserted) {
        const auto number = numbers_.FindOrAdd(first, uint32{0});
        if (!number) {
            return Result<Name>::Failure(number.Error());
        }

        numbered.Clear();
        ++*number.Value().value;
        if (auto written = numbered.TryAppendFormat("{}_{}", base.View(), *number.Value().value);
            !written) {
            return Result<Name>::Failure(written.Error());
        }

        name = pool_.TryIntern(numbered.View());
        if (!name) {
            return name;
        }

        outcome = used_.Add(RigElementKey{source.kind, name.Value()});
    }

    if (!outcome) {
        return Result<Name>::Failure(outcome.Error());
    }

    if (name.Value() != source.name) {
        if (auto kept = renamed_.Insert(source, name.Value()); !kept) {
            return Result<Name>::Failure(kept.Error());
        }

        if (auto kept = oldNames_.Add(source.name); !kept) {
            return Result<Name>::Failure(kept.Error());
        }
    }

    return name;
}

} // namespace rocks::exchange_detail
