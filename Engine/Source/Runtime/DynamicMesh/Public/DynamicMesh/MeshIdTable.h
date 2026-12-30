#pragma once

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <DynamicMesh/MeshIndexPair.h>
#include <Platform/Memory.h>

namespace rocks::detail {

// 요소 번호마다 값 하나를 두는 배열이다. 적지 않은 번호의 값은 Value{}다. 메시가 요소를 더하기 전에
// Reserve로 자리를 잡아 두므로 Set은 실패하지 않는다.
template <typename Value>
class MeshIdTable {
public:
    explicit MeshIdTable(Allocator& allocator) noexcept : values_(allocator) {
    }

    Value Get(uint32 id) const noexcept {
        return id < values_.Size() ? values_[id] : Value{};
    }

    void Set(uint32 id, const Value& value) noexcept {
        if (id >= values_.Size()) {
            // -0도 적은 값이다. 버리면 복사한 메시의 값이 비트까지 같지 않다.
            const Value unset{};
            if (platform::MemoryEquals(&value, &unset, sizeof(Value))) {
                return;
            }

            const Value kept = value;
            ROCKS_ASSERT(id < values_.Capacity());
            const bool resized = values_.TryResize(usize{id} + 1).IsOk();
            ROCKS_ASSERT(resized);
            values_[id] = kept;
            return;
        }

        values_[id] = value;
    }

    usize Capacity() const noexcept {
        return values_.Capacity();
    }

    // 이 번호부터는 적은 값이 없다.
    uint32 Size() const noexcept {
        return static_cast<uint32>(values_.Size());
    }

    Result<void> Reserve(usize capacity) noexcept {
        return values_.TryReserve(capacity);
    }

    void Clear() noexcept {
        values_.Clear();
    }

    // map은 옛 번호에서 새 번호로 가는 표다. 새 번호가 옛 번호보다 크지 않다.
    void Compact(const Array<uint32>& map) noexcept {
        usize end = 0;
        for (usize id = 0; id < values_.Size() && id < map.Size(); ++id) {
            if (map[id] != InvalidMeshId) {
                values_[map[id]] = values_[id];
                end = usize{map[id]} + 1;
            }
        }

        const bool resized = values_.TryResize(end).IsOk();
        ROCKS_ASSERT(resized);
    }

private:
    Array<Value> values_;
};

} // namespace rocks::detail
