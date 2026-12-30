#include <Core/Math/MathUtility.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphSchema.h>

// 입력 핀 값 편집의 명령 만들기와 schema 기본 hook이다(Docs/Design/NodeGraph 11.4.7절 NG5e2
// GD-V51).
namespace rocks::nodegraph {

namespace {

// kind가 쓰는 성분이 모두 유한한지다(성분 없는 kind는 참).
bool PinValueComponentsFinite(const GraphPinValue& value) noexcept {
    const uint32 count = GraphPinValueComponentCount(value.kind);
    for (uint32 index = 0; index < count; ++index) {
        if (!math::IsFinite(value.components[index])) {
            return false;
        }
    }

    return true;
}

// 두 byte 열이 같은지다.
bool PinValueBytesEqual(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

const PinValueEntry* FindInputDefault(const GraphNode& node, Name pin) noexcept {
    for (const PinValueEntry& entry : node.inputDefaults) {
        if (entry.pin == pin) {
            return &entry;
        }
    }

    return nullptr;
}

Result<void> BuildPinValueCommands(const GraphSchema& schema, const GraphPinValueQuery& query,
                                   const GraphPinValueInfo& info, const GraphPinValue& value,
                                   GraphCommandList& out, GraphPinValueReject& reject) noexcept {
    reject = GraphPinValueReject{};
    if (query.node == nullptr || query.descriptor == nullptr || query.allocator == nullptr ||
        value.kind != info.kind || info.kind == GraphPinValueKind::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!PinValueComponentsFinite(value)) {
        reject.nonFinite = true;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *query.allocator;
    Array<uint8> encoded(allocator);
    if (auto written = schema.EncodePinValue(query, value, encoded, reject); !written) {
        return written;
    }

    // 기본값은 schema가 정한 값이라 거부되면 schema의 잘못이다(사유를 화면에 넘기지 않는다).
    Array<uint8> defaultBytes(allocator);
    GraphPinValueReject defaultReject;
    if (auto written = schema.EncodePinValue(query, info.defaultValue, defaultBytes, defaultReject);
        !written) {
        return written;
    }

    const PinValueEntry* stored = FindInputDefault(*query.node, query.pin);
    if (PinValueBytesEqual(encoded.View(), defaultBytes.View())) {
        if (stored == nullptr) {
            return Result<void>::Success();
        }

        return out.ResetInputDefault(query.graph, query.node->id, query.pin);
    }

    if (stored != nullptr) {
        // 저장 byte를 그대로 비교하지 않고 다시 쓴 byte로 본다(다른 writer가 쓴 같은 값도 같다).
        GraphPinValue current;
        current.kind = info.kind;
        auto decoded = schema.DecodePinValue(query, stored->value.bytes.View(), current);
        if (!decoded && decoded.Error() == ErrorCode::OutOfMemory) {
            return decoded;
        }

        if (decoded && current.kind == info.kind && PinValueComponentsFinite(current)) {
            Array<uint8> storedBytes(allocator);
            GraphPinValueReject storedReject;
            auto rewritten = schema.EncodePinValue(query, current, storedBytes, storedReject);
            if (!rewritten && rewritten.Error() == ErrorCode::OutOfMemory) {
                return rewritten;
            }

            if (rewritten && PinValueBytesEqual(encoded.View(), storedBytes.View())) {
                return Result<void>::Success();
            }
        }
    }

    return out.SetInputDefault(query.graph, query.node->id, query.pin, encoded.View());
}

Result<void> GraphSchema::DescribePinValue(const GraphPinValueQuery& query,
                                           GraphPinValueInfo& out) const noexcept {
    static_cast<void>(query);
    out.kind = GraphPinValueKind::None;
    return Result<void>::Success();
}

Result<void> GraphSchema::DecodePinValue(const GraphPinValueQuery& query, Span<const uint8> record,
                                         GraphPinValue& out) const noexcept {
    static_cast<void>(query);
    static_cast<void>(record);
    static_cast<void>(out);
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> GraphSchema::EncodePinValue(const GraphPinValueQuery& query,
                                         const GraphPinValue& value, Array<uint8>& out,
                                         GraphPinValueReject& reject) const noexcept {
    static_cast<void>(query);
    static_cast<void>(value);
    static_cast<void>(out);
    static_cast<void>(reject);
    return Result<void>::Failure(ErrorCode::Unsupported);
}

StringView GraphSchema::PinValueRejectMessage(uint32 reasonCode) const noexcept {
    static_cast<void>(reasonCode);
    return StringView();
}

} // namespace rocks::nodegraph
