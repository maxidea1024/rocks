#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::commandlet_host {

inline constexpr StringView ClipRetargetName = "clip-retarget";

// clip-retarget --retarget=<에셋> --source-mesh=<에셋> --target-mesh=<에셋> <에셋|폴더>...
//               [--folder=<폴더>] [--prefix=<글>] [--suffix=<글>]
//               [--replace-from=<글> [--replace-to=<글>]]
//               [--profile=<이름>]... [--game-value=<이름>=<값>]... [--keep-all-bones]
//               [--overwrite] [--check] [--project=<dir>] [--wait=<초>]
//
// 클립과 컴포지션을 다른 메시의 새 에셋으로 만든다(PlanClipRetarget, RunClipRetarget —
// Docs/Design/PoseRetarget 6.5절). 폴더를 주면 그 아래의 것을 모두 넣고, 원본 메시의 뼈대를 쓰지
// 않는 것은 건너뛴다. 하나가 실패해도 나머지를 계속한다. --check는 계획만 찍고 아무것도 쓰지
// 않는다.
//
//   clip-retarget --retarget=/Game/Anim/RTG_HumanToDwarf --source-mesh=/Game/Human/Body
//       --target-mesh=/Game/Dwarf/Body --folder=/Game/Dwarf/Anims --suffix=_Dwarf /Game/Human/Anims
//
// context는 AssetCommandContext다. 그 allocator는 여러 스레드가 함께 써도 되는 것이어야 한다.
//
// 종료 코드: 건너뛴 것 말고 모두 만들었거나 이미 있으면 0, 만들지 못한 것이 있거나 만든 컴포지션을
// 재생할 수 없거나 모두 건너뛰었으면 1, 사용법 오류 2. 오류: 메모리 부족, 출력 실패.
ROCKS_POSERETARGETCOMMANDLETS_API Result<int32>
RunClipRetargetCommand(void* context, Span<const StringView> args,
                       CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
