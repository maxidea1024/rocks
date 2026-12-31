#include "ExchangeRigControlTable.h"
#include "ExchangeRigHierarchyTable.h"
#include "ExchangeRigMathTable.h"
#include "ExchangeRigNodeTable.h"
#include "ExchangeRigSolverTable.h"
#include "ExchangeRigSplineTable.h"
#include "ExchangeRigWorldTable.h"

namespace rocks::exchange_detail {

namespace exchange_rig_tables {

constexpr ExchangeRigTableText Others[] = {
    // 화면이나 로그에만 내보내는 노드다.
    {"RigVMDispatch_", R"(
Print
  skip
)"},
};

} // namespace exchange_rig_tables

Result<void> AddExchangeRigTables(ExchangeRigNodeTable& table) noexcept {
    const Span<const ExchangeRigTableText> groups[] = {
        exchange_rig_tables::Others, ExchangeRigMathTables(),   ExchangeRigHierarchyTables(),
        ExchangeRigControlTables(),  ExchangeRigSolverTables(), ExchangeRigSplineTables(),
        ExchangeRigWorldTables()};
    for (const Span<const ExchangeRigTableText> group : groups) {
        for (const ExchangeRigTableText& text : group) {
            if (auto added = table.Add(text); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
