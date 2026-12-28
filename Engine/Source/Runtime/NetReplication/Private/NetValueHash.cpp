#include "NetPlacedNames.h"
#include "NetStateWire.h"
#include "NetSumReferences.h"

#include <ContentHashing/Blake3Hasher.h>
#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetValueHash.h>

namespace rocks::net {

namespace {

class ValueHashReferences final : public NetSumReferences {
public:
    using NetSumReferences::NetSumReferences;

    Result<NetObjectReference> FindObject(ObjectHandle, bool) noexcept override {
        return Result<NetObjectReference>::Success(NetObjectReference{});
    }

    Result<void> CheckName(Name name) noexcept override {
        if (names_ == nullptr) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }

        const auto text = names_->Acquire(name);
        return text ? Result<void>::Success() : Result<void>::Failure(text.Error());
    }

    Result<void> CheckClass(TypeId, TypeId) noexcept override {
        return Result<void>::Success();
    }
};

// 버릴 때 상태 밖 블록까지 돌려주는 상태 하나다.
class ScratchState {
public:
    explicit ScratchState(const NetSchema& schema) noexcept : schema_(schema) {
    }

    ~ScratchState() {
        if (!cells_.IsEmpty()) {
            schema_.ReleaseState(View());
        }
    }

    ScratchState(const ScratchState&) = delete;
    ScratchState& operator=(const ScratchState&) = delete;

    Result<void> TryInitialize() noexcept {
        static_assert(sizeof(uint64) == NetStateAlignment);
        auto sized = cells_.TryResize((schema_.StateSize() + sizeof(uint64) - 1) / sizeof(uint64));
        if (sized && !cells_.IsEmpty()) {
            schema_.InitializeState(View());
        }

        return sized;
    }

    Span<uint8> View() noexcept {
        return Span<uint8>(reinterpret_cast<uint8*>(cells_.Data()), schema_.StateSize());
    }

private:
    const NetSchema& schema_;
    Array<uint64> cells_{NetAllocator()};
};

void AddWord(Blake3Hasher& hasher, uint32 value) noexcept {
    uint8 bytes[sizeof(value)];
    for (uint8& byte : bytes) {
        byte = static_cast<uint8>(value);
        value >>= NetBitsPerByte;
    }

    hasher.Update(Span<const uint8>(bytes));
}

} // namespace

Result<ContentHash> HashNetValues(const NetTypeSchema& type, const Object& object,
                                  NamePool* names) noexcept {
    using Hashed = Result<ContentHash>;
    const NetSchema& schema = type.Schema();
    const NetPlacedNames placed;
    ValueHashReferences references(names, placed);
    const NetValueContext context{.references = &references};
    ScratchState state(schema);
    if (auto ready = state.TryInitialize(); !ready) {
        return Hashed::Failure(ready.Error());
    }

    Blake3Hasher hasher;
    Array<uint8> scratch(NetAllocator());
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        // 거절된 값은 상태를 바꾸지 않는다. 보내는 쪽도 그렇게 하므로 처음 상태로 더한다.
        const auto quantized =
            schema.Quantize(field, type.Value(object, field), state.View(), context);
        const ErrorCode refused = quantized ? ErrorCode::None : quantized.Error();
        if (refused == ErrorCode::OutOfMemory) {
            return Hashed::Failure(refused);
        }

        NetFieldMask only;
        only.Set(field);
        const auto sum =
            SumFields(schema, state.View(), only, NetAudience::Controller, context, scratch);
        if (!sum) {
            return Hashed::Failure(sum.Error());
        }

        AddWord(hasher, static_cast<uint32>(refused));
        AddWord(hasher, sum.Value());
    }

    return Hashed::Success(hasher.Finish());
}

} // namespace rocks::net
