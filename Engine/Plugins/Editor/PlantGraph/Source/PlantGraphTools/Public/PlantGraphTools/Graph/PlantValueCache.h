#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Graph/PlantValue.h>

// 지문으로 찾는 계산 결과다(Docs/Design/Foliage 15.5절). PlantGraphRunner가 쓴다. 넘치면 가장 오래
// 쓰지 않은 것부터 버린다. 스레드: 한 번에 한 스레드가 쓴다.
namespace rocks::plant {

class ROCKS_PLANTGRAPHTOOLS_API PlantValueCache {
public:
    // 계산이 낸 경고 하나다. problem의 노드와 그래프는 비어 있고, 그 계산의 지문으로 찾는다.
    struct Warning {
        ContentHash step;
        PlantGraphProblem problem;
    };

    // 결과 하나와, 그것을 얻기까지의 모든 계산이 낸 경고다. 앞의 결과가 버려진 뒤에도 앞의 경고를
    // 알릴 수 있다.
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : warnings(allocator) {
        }

        ContentHash fingerprint;
        PlantValue value;
        Array<Warning> warnings;
        usize bytes = 0;
        uint64 lastUse = 0;
    };

    // 담는 결과 수의 상한이다. 작은 식물의 값을 끌어 바꾸는 동안 끝없이 늘지 않게 한다.
    static constexpr usize MaxEntries = 1024;

    PlantValueCache(Allocator& allocator, usize maxBytes) noexcept;

    // 없으면 null이다. 다음 Store나 Clear까지 유효하다.
    const Entry* Find(const ContentHash& fingerprint) noexcept;

    // 상한보다 큰 값과 담을 메모리가 없는 값은 담지 않는다. 다시 계산하면 되므로 오류가 아니다.
    void Store(const ContentHash& fingerprint, const PlantValue& value,
               Span<const Warning> warnings) noexcept;

    void Clear() noexcept;

    usize ByteSize() const noexcept {
        return bytes_;
    }

private:
    void RemoveOldest() noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
    usize maxBytes_;
    usize bytes_ = 0;
    uint64 uses_ = 0;
};

} // namespace rocks::plant
