#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Graphics/DeviceTypes.h>

namespace rocks::graphics {

// 기록 하나 안에서 이미 복사한 Sampler table을 원본 목록으로 다시 찾는 표다(Docs/Design/RenderBase
// 9.13절 4항). shader-visible sampler heap은 2048칸이 한도라, 머티리얼이 번갈아 나올 때마다 같은
// table을 새로 복사하면 그리기 수백 번에 heap이 찬다. UE의 FD3D12SamplerMap에 대응한다.
//
// 사용 예(backend):
//   if (const uint64* table = tables.Find(samplers)) { return *table; }
//   const uint64 copied = CopyToRing(samplers);
//   tables.Remember(samplers, copied);
//   ...
//   tables.Clear();   // 다음 기록 앞: 복사한 구간은 그 기록의 fence까지만 산다
//
// 스레드 안전하지 않다. backend가 자기 잠금 안에서 쓴다.
class ROCKS_GRAPHICS_API SamplerTableCache {
public:
    explicit SamplerTableCache(Allocator& allocator) noexcept;

    // samplers와 칸 수·순서까지 같은 목록으로 기억한 값이다. 없으면 null이다. 포인터는 다음
    // Remember·Clear까지 유효하다.
    const uint64* Find(Span<const uint32> samplers) const noexcept;

    // samplers를 복사한 table의 위치를 기억한다. 빈 목록이나 MaxStageSamplers를 넘는 목록, 할당
    // 실패는 기억하지 않는다(다음에 다시 복사할 뿐이라 결과는 같다).
    void Remember(Span<const uint32> samplers, uint64 table) noexcept;

    // 기억한 table을 모두 잊는다. 잡은 메모리는 다음 기록이 다시 쓴다.
    void Clear() noexcept;

    usize Count() const noexcept {
        return tables_.Count();
    }

private:
    struct Key {
        uint32 count = 0;
        uint32 samplers[MaxStageSamplers] = {};

        bool operator==(const Key& other) const noexcept;
    };

    struct KeyHash {
        uint64 operator()(const Key& key) const noexcept;
    };

    static bool MakeKey(Span<const uint32> samplers, Key& key) noexcept;

    HashMap<Key, uint64, KeyHash> tables_;
};

} // namespace rocks::graphics
