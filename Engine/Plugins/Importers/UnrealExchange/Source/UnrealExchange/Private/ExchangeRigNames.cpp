#include "ExchangeRigNames.h"

#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::exchange_detail {

namespace exchange_rig_names {

// text의 '/'를 '_'로 바꿔 out에 둔다.
Result<void> ReplaceSeparators(StringView text, String& out) noexcept {
    if (auto assigned = out.TryAssign(text); !assigned) {
        return assigned;
    }

    const auto replaced = out.TryReplace("/", "_");
    return replaced ? Result<void>::Success() : Result<void>::Failure(replaced.Error());
}

} // namespace exchange_rig_names

Result<Name> ExchangeRigNames::CellName(NamePool& pool, Allocator& allocator, StringView text,
                                        StringView path) noexcept {
    StringBuilder<128> whole(allocator);
    auto written =
        path.IsEmpty() ? whole.TryAppend(text) : whole.TryAppendFormat("{}.{}", text, path);
    String name(allocator);
    written = written ? exchange_rig_names::ReplaceSeparators(whole.View(), name) : Move(written);
    return written ? pool.TryIntern(name.View()) : Result<Name>::Failure(written.Error());
}

Result<Name> ExchangeRigNames::Add(const RigElementKey& source, StringView text) noexcept {
    String base(allocator_);
    if (auto replaced = exchange_rig_names::ReplaceSeparators(text, base); !replaced) {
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
