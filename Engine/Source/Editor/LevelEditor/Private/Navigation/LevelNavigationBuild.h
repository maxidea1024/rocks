#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class NavigationSystem;
class World;

} // namespace rocks

namespace rocks::editor {

struct ShellCommandletContext;

// 레벨 하나의 navmesh를 짓거나 살핀 결과다.
enum class LevelNavigationOutcome : uint8 {
    // 새로 지어 저장했다.
    Built,
    // 저장한 navmesh가 레벨과 맞다(살필 때만).
    Current,
    // 다시 지어야 한다(살필 때만).
    Outdated,
    // 경계 volume과 저장한 데이터가 없거나 맵이 navigation을 껐다. 저장하지 않았다.
    Skipped,
    // 열거나 짓거나 저장하지 못했다. 까닭은 표준 오류에 썼다.
    Failed
};

// 레벨을 하나씩 열어 navmesh를 짓고 저장한다(Docs/Design/Navigation 14.12절 — 명령
// build-navigation). 충돌 형상을 가진 메시가 모두 온 뒤에 짓는다. 읽지 못한 메시가 있으면 그 자리가
// 빈 navmesh가 되므로 저장하지 않는다.
//
// 사용 예:
//   LevelNavigationBuild build(context, "build-navigation");
//   auto built = build.Build("/Game/Maps/Alps");
//   if (!built) { return Result<int32>::Failure(built.Error()); }
//   if (built.Value() == LevelNavigationOutcome::Failed) { ++failures; }
class LevelNavigationBuild final {
public:
    // 에셋 읽기가 이만큼 나아가지 않으면 그 레벨을 포기한다.
    static constexpr uint32 DefaultStallMilliseconds = 10 * 60 * 1000;

    // context와 command는 이 객체보다 오래 산다.
    LevelNavigationBuild(ShellCommandletContext& context, StringView command) noexcept
        : context_(context), command_(command) {
    }

    // path의 레벨을 열어 짓고 저장한다. 앞에 열린 레벨은 버리고 닫는다. 오류: 출력 실패, 할당 실패.
    Result<LevelNavigationOutcome> Build(StringView path) noexcept;

    // path의 레벨을 열어 다시 지어야 하는지만 본다. 메시를 기다리지 않는다. 오류는 Build와 같다.
    Result<LevelNavigationOutcome> Check(StringView path) noexcept;

private:
    using Outcome = Result<LevelNavigationOutcome>;

    // 앞의 레벨을 닫고 path를 연다. 거짓이면 까닭을 썼다.
    Result<bool> Open(StringView path) noexcept;
    // 형상이 모두 올 때까지 편집 World와 에셋을 진행한다. 나아가지 않으면 거짓이다.
    bool WaitForGeometry(World& world, const NavigationSystem& navigation) noexcept;
    // 형상을 내야 하는데 메시를 읽지 못한 컴포넌트를 적고 그 수를 돌려준다.
    Result<uint32> ReportUnreadMeshes(World& world, StringView path) noexcept;
    // 지을 것도 지울 것도 없는 레벨인지다.
    Result<bool> HasNothingToBuild(NavigationSystem& navigation) noexcept;

    template <typename... Args>
    Outcome Fail(StringView format, const Args&... args) noexcept;

    ShellCommandletContext& context_;
    StringView command_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
