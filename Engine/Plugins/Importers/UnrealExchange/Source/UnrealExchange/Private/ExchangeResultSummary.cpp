#include "ExchangeResultSummary.h"

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>

#include "ExchangeControlRigTags.h"
#include "ExchangeMaterialResult.h"
#include "ExchangeResultTag.h"

namespace rocks::exchange_detail {

namespace exchange_result_summary {

constexpr usize MaterialResultCount =
    sizeof(MaterialResultValues) / sizeof(MaterialResultValues[0]);
constexpr usize RigResultCount = sizeof(RigResultValues) / sizeof(RigResultValues[0]);

struct MissingNode {
    StringView type;
    uint32 rigCount = 0;
};

struct Summary {
    explicit Summary(Allocator& allocator) noexcept : missing(allocator) {
    }

    // 번호는 결과의 번호 - 1이다.
    uint32 materials[MaterialResultCount] = {};
    uint32 rigs[RigResultCount] = {};
    uint64 convertedNodes = 0;
    uint64 nodes = 0;
    // UE 노드의 타입마다 그것이 든 rig의 수다. 글은 색인의 것이다.
    OrderedMap<StringView, uint32> missing;
};

void CountResult(Span<const StringView> values, StringView value, Span<uint32> counts) noexcept {
    const uint64 number = ResultNumber(values, value);
    if (number != UnknownResult) {
        ++counts[static_cast<usize>(number - 1)];
    }
}

Result<void> AddTag(const PackageTag& tag, Summary& out) noexcept {
    const StringView key = tag.key.View();
    const StringView value = tag.value.View();
    if (key == MaterialResultTag) {
        CountResult(MaterialResultValues, value, out.materials);
    } else if (key == RigResultTag) {
        CountResult(RigResultValues, value, out.rigs);
    } else if (key == RigNodesTag) {
        StringView left;
        StringView right;
        if (value.Split(RigNodesSeparator, left, right)) {
            const auto converted = TryParseUInt64(left);
            const auto count = TryParseUInt64(right);
            out.convertedNodes += converted && count ? converted.Value() : 0;
            out.nodes += converted && count ? count.Value() : 0;
        }
    } else if (key == UntranslatedRigNodeTag) {
        auto found = out.missing.FindOrAdd(value);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        ++*found.Value().value;
    }

    return Result<void>::Success();
}

Result<void> AppendMissing(StringBuilderBase& out, StringView command, const Summary& summary,
                           Allocator& allocator) noexcept {
    Array<MissingNode> rows(allocator);
    auto kept = Result<void>::Success();
    summary.missing.ForEach([&](StringView type, uint32 rigCount) noexcept {
        kept = kept ? rows.TryPushBack(MissingNode{type, rigCount}) : Move(kept);
    });
    if (!kept) {
        return kept;
    }

    algo::Sort(rows.View(), [](const MissingNode& left, const MissingNode& right) noexcept {
        return left.rigCount != right.rigCount
                   ? left.rigCount > right.rigCount
                   : StringView::CompareBytes(left.type, right.type) < 0;
    });
    for (const MissingNode& row : rows) {
        if (auto appended = out.TryAppendFormat(
                "{}: control rig node not converted: {} ({} {})\n", command, row.type, row.rigCount,
                row.rigCount == 1 ? StringView("rig") : StringView("rigs"));
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

uint32 Sum(Span<const uint32> counts) noexcept {
    uint32 sum = 0;
    for (const uint32 count : counts) {
        sum += count;
    }

    return sum;
}

} // namespace exchange_result_summary

Result<void> AppendResultSummary(StringBuilderBase& out, StringView command,
                                 const ExchangeImportResult& result, const AssetIndex& index,
                                 Allocator& allocator) noexcept {
    using namespace exchange_result_summary;
    Summary summary(allocator);
    for (const uint32 asset : result.Order()) {
        const ExchangeAssetOutcome& outcome = result.Outcome(asset);
        if (outcome.state != ExchangeOutcomeState::Created &&
            outcome.state != ExchangeOutcomeState::Reimported) {
            continue;
        }

        const auto entry = index.FindById(outcome.id);
        if (!entry) {
            continue;
        }

        for (const PackageTag& tag : entry.Value()->tags) {
            if (auto added = AddTag(tag, summary); !added) {
                return added;
            }
        }
    }

    auto done = Result<void>::Success();
    if (Sum(summary.materials) != 0) {
        done =
            out.TryAppendFormat("{}: materials: {} translated, {} baked, {} default\n", command,
                                summary.materials[0], summary.materials[1], summary.materials[2]);
    }

    if (done && Sum(summary.rigs) != 0) {
        done = out.TryAppendFormat("{}: control rigs: {} converted, {} disabled\n", command,
                                   summary.rigs[0], summary.rigs[1]);
    }

    if (done && summary.nodes != 0) {
        done = out.TryAppendFormat("{}: control rig nodes: {} of {} converted\n", command,
                                   summary.convertedNodes, summary.nodes);
    }

    return done ? AppendMissing(out, command, summary, allocator) : Move(done);
}

} // namespace rocks::exchange_detail
