#include "WireWalk.h"

#include <Core/Containers/HashSet.h>
#include <Object/PropertyBagFieldCodec.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/PropertyBagWire.h>

// 그래프에 저장된 PropertyBag 배치 모으기다(CollectGraphPropertyBags). 계약은 ObjectGraph.h다.
namespace rocks {

namespace graph_property_bags_cpp {

namespace {

struct BagLayouts {
    Allocator& allocator;
    Array<Array<PropertyBagPropertyDesc>>& out;
    HashSet<Guid> seen;
};

Result<void> AddLayout(Span<const uint8> content, void* user) noexcept {
    BagLayouts& layouts = *static_cast<BagLayouts*>(user);
    auto reader = ArchiveReader::Create(content, wire_walk::WalkLimits(content.Size()));
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    Array<PropertyBagWireDesc> stored(layouts.allocator);
    auto wire = ReadPropertyBagField(reader.Value(), static_cast<uint32>(MaxPropertyBagProperties),
                                     &stored);
    if (!wire) {
        return Result<void>::Failure(wire_walk::WalkError(wire.Error()));
    }

    if (wire.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    // 저장된 배치 ID를 믿지 않고 서술에서 다시 계산한다.
    Array<PropertyBagPropertyDesc> descs(layouts.allocator);
    auto type = detail::CopyPropertyBagWireDescs(layouts.allocator, stored.View(), descs);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (layouts.seen.Contains(type.Value())) {
        return Result<void>::Success();
    }

    if (auto added = layouts.seen.Add(type.Value()); !added) {
        return Result<void>::Failure(added.Error());
    }

    return layouts.out.TryPushBack(Move(descs));
}

} // namespace

} // namespace graph_property_bags_cpp

Result<void> CollectGraphPropertyBags(Allocator& allocator, Span<const uint8> bytes,
                                      const ObjectGraphLimits& limits,
                                      Array<Array<PropertyBagPropertyDesc>>& out) noexcept {
    using namespace graph_property_bags_cpp;
    out.Clear();
    Array<GraphNodeTableEntry> nodes(allocator);
    if (auto read = ReadGraphNodeTable(allocator, bytes, limits, nodes); !read) {
        return read;
    }

    BagLayouts layouts{allocator, out, HashSet<Guid>(allocator)};
    for (const GraphNodeTableEntry& node : nodes) {
        auto scanned = ScanWirePropertyBags(allocator, static_cast<uint32>(WireType::Record),
                                            node.record, &AddLayout, &layouts);
        if (!scanned) {
            out.Clear();
            return Result<void>::Failure(scanned.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
