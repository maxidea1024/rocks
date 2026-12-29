#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

// 도는 그래프의 이름을 글로 옮겨 둔 표다(Docs/Design/AnimationGraph 26.2절). 도는 그래프의 이름은
// 게임의 pool에 있고 그 pool은 창보다 먼저 사라질 수 있다. 같은 이름은 한 번만 옮기므로 프레임마다
// 불러도 할당하지 않는다. UI 스레드 전용이다.
//
// 사용 예:
//   auto group = names.Add(program.Names(), playback.syncGroup);
//   ... names.View(group.Value()) ...
class AnimationGraphLiveNames final {
public:
    explicit AnimationGraphLiveNames(Allocator& allocator) noexcept
        : allocator_(allocator), names_(allocator), texts_(allocator) {
    }

    // name의 번호다. 오류: pool의 것이 아님 StaleHandle, 할당 실패.
    Result<uint32> Add(NamePool& pool, Name name) noexcept;

    // Add가 준 번호의 글이다. 다음 Add까지 유효하다.
    StringView View(uint32 index) const noexcept {
        return texts_[index].View();
    }

    // 번호를 모두 잊는다. 다른 대상을 볼 때 부른다.
    void Clear() noexcept;

private:
    Allocator& allocator_;
    // 둘은 같은 순서다.
    Array<Name> names_;
    Array<String> texts_;
};

} // namespace rocks::editor
