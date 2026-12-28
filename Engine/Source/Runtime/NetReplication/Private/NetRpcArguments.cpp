#include "NetRpcArguments.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetPacketWriter.h>
#include <Object/FunctionCall.h>

namespace rocks::net {
namespace {

// 매개변수가 예측 필드일 수는 없으므로 두 쪽이 같은 값이기만 하면 된다.
constexpr NetAudience ArgumentAudience = NetAudience::Controller;

// field의 값의 주소다. parameter는 그 매개변수의 값이다.
void* AddressOf(const NetSchemaField& field, void* parameter) noexcept {
    return field.memberAddress != nullptr ? field.memberAddress(parameter) : parameter;
}

} // namespace

NetRpcArguments::NetRpcArguments() noexcept : cells_(NetAllocator()) {
}

NetRpcArguments::NetRpcArguments(NetRpcArguments&& other) noexcept
    : schema_(other.schema_), cells_(Move(other.cells_)) {
    other.schema_ = nullptr;
}

NetRpcArguments::~NetRpcArguments() {
    if (schema_ != nullptr && !cells_.IsEmpty()) {
        schema_->ReleaseState(State());
    }
}

Result<void> NetRpcArguments::TryOpen(const NetRpcSchema& rpc) noexcept {
    static_assert(alignof(uint64) >= NetStateAlignment);
    const NetSchema& schema = *rpc.arguments;
    if (auto grown = cells_.TryResize((schema.StateSize() + sizeof(uint64) - 1) / sizeof(uint64));
        !grown) {
        return grown;
    }

    schema_ = &schema;
    if (!cells_.IsEmpty()) {
        schema.InitializeState(State());
    }

    return Result<void>::Success();
}

Span<uint8> NetRpcArguments::State() noexcept {
    return Span<uint8>(reinterpret_cast<uint8*>(cells_.Data()), schema_->StateSize());
}

Span<const uint8> NetRpcArguments::State() const noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(cells_.Data()), schema_->StateSize());
}

Result<void> NetRpcArguments::TryCapture(const NetRpcSchema& rpc, Span<const void* const> values,
                                         const NetValueContext& context,
                                         StringView& failed) noexcept {
    if (auto opened = TryOpen(rpc); !opened) {
        return opened;
    }

    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        const NetSchemaField& each = schema_->Fields()[field];
        const void* value = AddressOf(each, const_cast<void*>(values[each.source]));
        if (auto taken = schema_->Quantize(field, value, State(), context); !taken) {
            failed = each.name;
            return Result<void>::Failure(taken.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> NetRpcArguments::TryRead(const NetRpcSchema& rpc, NetBitReader& reader,
                                      const NetValueContext& context) noexcept {
    if (auto opened = TryOpen(rpc); !opened) {
        return opened;
    }

    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        if (auto read = schema_->Read(field, reader, State(), ArgumentAudience, context); !read) {
            return Result<void>::Failure(read.Error());
        }
    }

    return Result<void>::Success();
}

void NetRpcArguments::Write(NetBitWriter& writer, const NetValueContext& context) const noexcept {
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        schema_->Write(field, State(), writer, ArgumentAudience, context);
    }
}

void NetRpcArguments::Describe(NetReferenceCodec& references, usize maxBytes,
                               StringBuilderBase& out) const noexcept {
    out.Append("(");
    const usize start = out.View().ByteCount();
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        const usize used = out.View().ByteCount() - start;
        if (used >= maxBytes) {
            out.AppendFormat(", {} more", schema_->Fields().Size() - field);
            break;
        }

        out.AppendFormat("{}{}: ", field == 0 ? "" : ", ", schema_->Fields()[field].name);
        (void)schema_->DescribeValue(field, State(), ArgumentAudience, &references,
                                     {.maxBytes = maxBytes - used}, out);
    }

    out.Append(")");
}

Result<void> NetRpcArguments::Store(FunctionCall& call,
                                    const NetValueContext& context) const noexcept {
    for (usize field = 0; field < schema_->Fields().Size(); ++field) {
        const NetSchemaField& each = schema_->Fields()[field];
        void* value = AddressOf(each, call.ArgumentSlot(each.source));
        if (auto stored = schema_->Dequantize(field, State(), value, context); !stored) {
            return stored;
        }
    }

    return Result<void>::Success();
}

Result<Span<uint8>> TryTakeRpcBuffer(Array<uint8>& scratch, const NetRpcSettings& settings,
                                     bool reliable) noexcept {
    const usize large = reliable ? settings.LargeLimit() : 0;
    const usize bytes = large > NetGuaranteedContentBytes ? large : NetGuaranteedContentBytes;
    if (scratch.Size() < bytes) {
        if (auto grown = scratch.TryResize(bytes); !grown) {
            return Result<Span<uint8>>::Failure(grown.Error());
        }
    }

    return Result<Span<uint8>>::Success(Span<uint8>(scratch.Data(), bytes));
}

bool CanSendRpc(uint32 bits, uint32 packetBits, const NetRpcSettings& settings,
                bool reliable) noexcept {
    return bits <= packetBits || (reliable && bits <= settings.LargeLimit() * NetBitsPerByte);
}

} // namespace rocks::net
