#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <NetReplication/NetPlacedDirectory.h>

namespace rocks::net {

struct NetPlacedNameHash {
    uint64 operator()(const NetPlacedName& name) const noexcept {
        const uint64 place = uint64{name.layout} << 32 | name.index;
        return MixHash(place ^ MixHash(name.entity.high ^ MixHash(name.entity.low)));
    }
};

// 배치 참조의 상태에 넣는 번호와 이름의 표다(Docs/Design/GameNetworking 6.58절). 번호는 1부터이고
// 이 프로세스에서만 뜻이 있다. 같은 이름은 언제나 같은 번호이고, 항목은 Clear까지 빠지지 않는다.
//
// 항목마다 마지막에 본 객체를 적는다. 그것이 바뀌면 앞의 것을 가리키던 필드를 다시 써야 하므로
// Changes에 모은다.
class ROCKS_NETREPLICATION_API NetPlacedNames {
public:
    // 두 쪽의 상한이 같아야 하므로 설정이 아니다. 보내는 쪽이 이것을 넘지 않는다.
    static constexpr uint32 MaxNames = 65'535;

    struct Entry {
        NetPlacedName name{};
        // 마지막에 본 객체다. 없었으면 null이다.
        ObjectHandle object{};
        bool seen = false; // object를 적은 적이 있다
        // 마지막에 본 것은 구성이 달라 가리키지 못했다. 그때 object는 null이다.
        bool layoutDiffers = false;
        bool toldLayout = false; // 구성이 다르다고 알렸다
        bool toldSilent = false; // 말없이 달라졌다고 알렸다
    };

    struct Change {
        uint32 number = 0;
        ObjectHandle previous{};
    };

    NetPlacedNames() noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(entries_.Size());
    }

    bool IsFull() const noexcept {
        return Count() == MaxNames;
    }

    // 없으면 더한다. 표가 찼으면 0이다. 오류: OutOfMemory.
    Result<uint32> FindOrAdd(const NetPlacedName& name) noexcept;

    // 없으면 0이다.
    uint32 Find(const NetPlacedName& name) const noexcept;

    // number는 FindOrAdd가 준 것이다.
    Entry& At(uint32 number) noexcept {
        return entries_[number - 1];
    }

    const Entry& At(uint32 number) const noexcept {
        return entries_[number - 1];
    }

    // 항목이 지금 이 객체다. 앞에 본 것과 다르면 Changes에 적는다. 구성이 달라 못 가리키게 된 것도
    // 다른 것이다. 필드를 다시 써야 거절을 세고 알린다. 오류: OutOfMemory(적힌 객체는 그대로다).
    Result<void> See(uint32 number, ObjectHandle object, bool layoutDiffers = false) noexcept;

    Span<const Change> Changes() const noexcept {
        return changes_.View();
    }

    void ClearChanges() noexcept {
        changes_.Clear();
    }

    void Clear() noexcept;

private:
    Array<Entry> entries_;
    HashMap<NetPlacedName, uint32, NetPlacedNameHash> numbers_;
    Array<Change> changes_;
};

} // namespace rocks::net
