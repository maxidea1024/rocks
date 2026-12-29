#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <InputActions/InputBinding.h>

// 매핑 순서 바꾸기다(Docs/Design/InputActions 9.4절 8). 끌어 놓은 것을 뽑아서 넣으므로 나머지의
// 순서는 그대로다(UE는 두 원소를 맞바꿔 두 칸 넘게 옮기면 사이의 순서가 뒤집힌다 — IAD23).
namespace rocks::editor {

// 끌어 놓은 자리가 대상의 위인지 아래인지다.
enum class InputDropSide : uint8 {
    Above,
    Below
};

// from 바인딩을 같은 묶음 안에서 target 바인딩의 위나 아래로 옮긴다. 묶음 안의 순서가 바뀌었으면
// 참이다. 두 바인딩은 같은 액션이어야 한다. 그 액션이 차지한 배열 자리들 안에서만 돌리므로 다른
// 액션의 바인딩은 제자리이고 묶음 순서도 그대로다. 할당하지 않는다.
//
// 사용 예(1a는 액션 1의 바인딩 a다):
//   // [1a, 2a, 1b, 2b, 1c]에서 1a를 1b 아래로 → [1b, 2a, 1a, 2b, 1c]
//   auto moved = TryMoveInputBinding(bindings, 0, 2, InputDropSide::Below);
//
// 오류: 범위 밖 번호·다른 액션은 InvalidArgument(목록은 그대로다).
Result<bool> TryMoveInputBinding(Array<input::InputBinding>& bindings, usize from, usize target,
                                 InputDropSide side) noexcept;

// moved 액션의 묶음을 target 액션의 묶음 위나 아래로 옮긴다. 묶음 순서가 바뀌면 배열을 묶음 순서로
// 늘어놓고(묶음 안의 순서는 그대로) 참을 돌려준다. 바뀌지 않으면 배열도 그대로이고 거짓이다.
//
// 오류: 그 액션의 바인딩이 없으면 InvalidArgument, 할당 실패는 OutOfMemory(목록은 그대로다).
Result<bool> TryMoveInputBindingGroup(Array<input::InputBinding>& bindings, const Guid& moved,
                                      const Guid& target, InputDropSide side) noexcept;

} // namespace rocks::editor
