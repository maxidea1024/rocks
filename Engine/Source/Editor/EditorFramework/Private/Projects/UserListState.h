#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 사용자 목록 파일을 어떻게 읽었는지다(UserListFile::Read).
enum class UserListState : uint8 {
    // 파일이 없다(빈 목록).
    Missing,
    // 읽었다(틀린 항목은 Warning과 함께 버렸을 수 있다).
    Loaded,
    // 형식이 틀려 빈 목록으로 시작한다. 원본은 다음 저장이 거부 원본 이름으로 남긴다.
    Rejected,
    // 읽지 못했다(크기 초과·권한·공유 위반). 빈 목록이고 저장은 그 파일을 덮어쓰지 않는다.
    Unreadable,
};

} // namespace rocks::editor
