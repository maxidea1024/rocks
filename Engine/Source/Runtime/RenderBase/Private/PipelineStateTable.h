#pragma once

#include "PipelineStateRecord.h"

#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks::render {

// 캐시에 등록한 상태의 목록이다. 내용이 같은 상태는 하나로 모은다. 상태는 표가 사라질 때까지
// 남는다. 스스로 잠그지 않는다 — PipelineCache가 자기 잠금 안에서 쓴다.
//
// 사용 예:
//   PipelineStateKey key(allocator);
//   if (!BuildPipelineStateKey(desc, key)) { return OutOfMemory; }   // 잠금 밖에서
//   auto record = table.FindOrAdd(desc, Move(key));                  // 잠금 안에서
class ROCKS_RENDERBASE_API PipelineStateTable final {
public:
    explicit PipelineStateTable(Allocator& allocator) noexcept;
    PipelineStateTable(const PipelineStateTable&) = delete;
    PipelineStateTable& operator=(const PipelineStateTable&) = delete;

    // key는 state로 만든 것이다. 해시가 같아도 내용을 모두 견준다. 이미 있으면 할당하지 않는다.
    // 메모리가 모자라면 OutOfMemory이고 표는 그대로다.
    Result<const PipelineStateRecord*> FindOrAdd(const graphics::PipelineDesc& state,
                                                 PipelineStateKey&& key) noexcept;

    usize Size() const noexcept {
        return records_.Size();
    }

private:
    // 찾기 표의 키다. 상태가 가진 키 byte를 빌린다.
    struct KeyView {
        explicit KeyView(const PipelineStateKey& key) noexcept;

        bool operator==(const KeyView& other) const noexcept;

        const uint8* data = nullptr;
        usize size = 0;
        uint64 hash = 0;
    };

    struct KeyViewHash {
        uint64 operator()(const KeyView& key) const noexcept {
            return key.hash;
        }
    };

    Allocator& allocator_;
    Array<UniquePtr<PipelineStateRecord>> records_;
    HashMap<KeyView, const PipelineStateRecord*, KeyViewHash> index_;
};

} // namespace rocks::render
