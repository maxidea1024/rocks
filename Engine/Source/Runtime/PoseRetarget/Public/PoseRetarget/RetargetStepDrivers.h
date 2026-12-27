#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/RetargetDrivenField.h>
#include <PoseRetarget/RetargetDrivenSource.h>

namespace rocks {

// step 하나에서 매 프레임 바뀌는 칸 모두다(Docs/Design/PoseRetarget 5.2절). 실행 사본과 연결이 함께
// 쓰므로 만든 뒤에는 바꾸지 않는다.
struct ROCKS_POSERETARGET_API RetargetStepDrivers {
    explicit RetargetStepDrivers(Allocator& allocator) noexcept : fields(allocator) {
    }

    bool IsEmpty() const noexcept {
        return fields.IsEmpty() && !enabled.IsDriven();
    }

    // chain의 줄에 이어진 칸이 있는지다.
    bool HasRow(Name chain) const noexcept;
    // 경로는 RetargetDrivenField의 것과 같다. 벡터, 회전, 구조체의 경로면 그 안의 칸이 하나라도
    // 이어졌는지다.
    bool HasField(Name chain, StringView field) const noexcept;

    // 설정의 칸이다. 자리마다 하나다.
    Array<RetargetDrivenField> fields;
    // step의 isEnabled가 읽는 곳과, 읽을 값이 없을 때의 값이다.
    RetargetDrivenSource enabled;
    bool isEnabled = true;
};

} // namespace rocks
