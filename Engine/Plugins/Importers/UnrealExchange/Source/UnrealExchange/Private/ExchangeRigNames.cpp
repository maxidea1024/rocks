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

    StringBuilder<128> numbered(allocator_);
    for (uint32 number = 0;; ++number) {
        numbered.Clear();
        const auto written = number == 0 ? numbered.TryAppend(base.View())
                                         : numbered.TryAppendFormat("{}_{}", base.View(), number);
        if (!written) {
            return Result<Name>::Failure(written.Error());
        }

        const auto name = pool_.TryIntern(numbered.View());
        if (!name) {
            return name;
        }

        const auto outcome = used_.Add(RigElementKey{source.kind, name.Value()});
        if (!outcome) {
            return Result<Name>::Failure(outcome.Error());
        }

        if (outcome.Value() != InsertOutcome::Inserted) {
            continue;
        }

        if (name.Value() != source.name) {
            if (auto kept = renamed_.Insert(source, name.Value()); !kept) {
                return Result<Name>::Failure(kept.Error());
            }
        }

        return name;
    }
}

} // namespace rocks::exchange_detail
