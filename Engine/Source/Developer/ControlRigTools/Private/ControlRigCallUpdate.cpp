#include "ControlRigCallUpdate.h"
#include "ControlRigFunctionPinRecord.h"

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigFunctionPin.generated.h>
#include <ControlRigTools/ControlRigFunctionPinKey.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

using PinRecords = Array<ControlRigFunctionPinRecord>;

// properties의 field에 적힌 핀들이다. 글은 properties를 가리킨다.
Result<void> ReadPins(const TypeSchema& schema, Span<const uint8> properties, StringView field,
                      PinRecords& out) noexcept {
    auto reader = OpenRigNodeProperties(schema, properties, out.GetAllocator());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto list =
        reader.Value().OpenStructArray(field, GeneratedType<ControlRigFunctionPin>::Schema());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto element = list.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        auto pin = ControlRigFunctionPinRecord::Read(element.Value());
        if (!pin) {
            return Result<void>::Failure(pin.Error());
        }

        if (auto added = out.TryPushBack(pin.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AddControlRigPinOwnerUpdate(const ControlRigCatalog& catalog, Guid graph,
                                         const nodegraph::GraphNode& node, StringView pinsField,
                                         Span<const uint8> properties,
                                         nodegraph::GraphCommandList& out) noexcept {
    const Span<const uint8> old = node.properties.bytes.View();
    if (old.Size() == properties.Size() &&
        platform::MemoryCompare(old.Data(), properties.Data(), old.Size()) == 0) {
        return Result<void>::Success();
    }

    Allocator& allocator = out.GetAllocator();
    PinRecords before(allocator);
    PinRecords after(allocator);
    if (!node.inputDefaults.IsEmpty()) {
        const TypeSchema& schema = catalog.Find(node.type)->Properties()();
        if (auto read = ReadPins(schema, old, pinsField, before); !read) {
            return read;
        }

        if (auto read = ReadPins(schema, properties, pinsField, after); !read) {
            return read;
        }
    }

    for (const ControlRigFunctionPinRecord& left : before) {
        bool isChanged = false;
        for (const ControlRigFunctionPinRecord& right : after) {
            isChanged = isChanged || (left.id == right.id && !left.type.IsSame(right.type));
        }

        // 이름이 없으면 적은 값도 없다. 성분의 핀에는 값을 적을 수 없다.
        auto key = catalog.Names().TryFind(ControlRigFunctionPinKey(left.id).View());
        if (!isChanged || !key) {
            continue;
        }

        for (const nodegraph::PinValueEntry& entry : node.inputDefaults) {
            if (!(entry.pin == key.Value())) {
                continue;
            }

            if (auto reset = out.ResetInputDefault(graph, node.id, entry.pin); !reset) {
                return reset;
            }
        }
    }

    return out.SetNodeProperties(graph, node.id, properties);
}

Result<void> AddControlRigCallUpdate(const ControlRigCatalog& catalog, Guid graph,
                                     const nodegraph::GraphNode& call,
                                     const ControlRigFunctionNodes& function,
                                     nodegraph::GraphCommandList& out) noexcept {
    const auto orSkip = [](ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error)
                                               : Result<void>::Success();
    };
    auto refreshed =
        RefreshControlRigFunctionCall(call.properties.bytes.View(), function, out.GetAllocator());
    if (!refreshed) {
        return orSkip(refreshed.Error());
    }

    auto added =
        AddControlRigPinOwnerUpdate(catalog, graph, call, "inputs", refreshed.Value().View(), out);
    return added ? Move(added) : orSkip(added.Error());
}

} // namespace rocks
