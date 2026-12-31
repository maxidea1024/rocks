#pragma once

#include "AnimationGraphLiveBlend.h"

#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::editor {

// 도는 그래프의 블렌드들을 옮겨 적은 것이다(Docs/Design/AnimationGraph 26.4절). 번호는
// AnimationGraphData::blends와 AnimationGraphSourceMap::blends의 것이다. 바뀐 블렌드만 다시
// 복사하므로 프레임마다 불러도 된다. UI 스레드 전용이다.
//
// 사용 예:
//   const auto changed = blends.Read(binding.Data().blends.View());
//   if (const auto blend = blends.Find(index)) { picture->Show(blend); }
class AnimationGraphLiveBlends final {
public:
    explicit AnimationGraphLiveBlends(Allocator& allocator) noexcept
        : allocator_(allocator), entries_(allocator) {
    }

    AnimationGraphLiveBlends(const AnimationGraphLiveBlends&) = delete;
    AnimationGraphLiveBlends& operator=(const AnimationGraphLiveBlends&) = delete;

    // blends와 달라졌는지를 준다. 오류: 할당 실패. 실패하면 비운다.
    Result<bool> Read(Span<const SharedPtr<const AnimationBlendData>> blends) noexcept;
    void Clear() noexcept;

    // 없는 번호면 null이다. 준 것은 이 목록에서 빠져도 그대로 쓸 수 있다.
    SharedPtr<AnimationGraphLiveBlend> Find(uint32 index) const noexcept;

private:
    struct Entry {
        // 같은 자료인지만 본다. 붙잡지 않는다.
        WeakPtr<const AnimationBlendData> source;
        SharedPtr<AnimationGraphLiveBlend> shown;
    };

    Result<bool> Fill(Span<const SharedPtr<const AnimationBlendData>> blends) noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
};

} // namespace rocks::editor
