#include "../Private/Shell/ShellProjectSwitch.h"
#include "../Private/Shell/ShellRelaunch.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 다른 프로젝트로 다시 띄우기 시험이다(Docs/Design/RocksStrata 30.4절 8 ST7c2): 인자 짓기(옵션만
// 남기고 기술자 경로를 끝에)와 절대 기술자 경로 짓기. 실제 실행은 완료 확인이 본다.
namespace shell_relaunch_tests_file {

using namespace rocks;
using namespace rocks::editor;

TEST(ProjectSwitchArguments_KeepOptionsAndReplaceTheProject) {
    SystemAllocator allocator;
    Array<StringView> out(allocator);
    // 시작 레벨(`--level=`)은 지금 프로젝트의 경로라 빠진다(38장 세부 8).
    const StringView original[] = {"--d3d12", "D:/Old/Old.rocksproject", "--frame-stats",
                                   "--level=/Game/Maps/Arena", "--log=Verbose"};
    REQUIRE(BuildProjectSwitchArguments(Span<const StringView>(original), "D:/New/New.rocksproject",
                                        out));
    REQUIRE(out.Size() == 4);
    CHECK(out[0] == "--d3d12");
    CHECK(out[1] == "--frame-stats");
    CHECK(out[2] == "--log=Verbose");
    CHECK(out[3] == "D:/New/New.rocksproject");

    // 엔진 전용 시작(위치 인자 없음)에서도 기술자 하나가 끝에 붙는다.
    REQUIRE(BuildProjectSwitchArguments({}, "D:/New/New.rocksproject", out));
    REQUIRE(out.Size() == 1);
    CHECK(out[0] == "D:/New/New.rocksproject");
}

TEST(ProjectSwitchArguments_RejectEmptyOrOptionLikePaths) {
    SystemAllocator allocator;
    Array<StringView> out(allocator);
    const StringView original[] = {"--d3d12"};
    CHECK(BuildProjectSwitchArguments(Span<const StringView>(original), "", out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        BuildProjectSwitchArguments(Span<const StringView>(original), "--self-test", out).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(out.IsEmpty());
}

TEST(ProjectSwitch_MakesAbsoluteDescriptorPaths) {
    SystemAllocator allocator;
    String out(allocator);
#if ROCKS_PLATFORM_WINDOWS
    REQUIRE(ShellProjectSwitch::MakeDescriptorPath(allocator, "D:\\Games\\Scene", "Scene", out));
    CHECK(out.View() == "D:/Games/Scene/Scene.rocksproject");
#else
    REQUIRE(ShellProjectSwitch::MakeDescriptorPath(allocator, "/games/Scene", "Scene", out));
    CHECK(out.View() == "/games/Scene/Scene.rocksproject");
#endif

    // 상대 폴더는 작업 폴더 기준 절대 경로가 된다(구분자 '/').
    REQUIRE(ShellProjectSwitch::MakeDescriptorPath(allocator, "Games/Scene", "Scene", out));
    CHECK(out.View().EndsWith("/Games/Scene/Scene.rocksproject"));
    CHECK(out.View().Find("\\") == StringView::NotFound);
#if ROCKS_PLATFORM_WINDOWS
    CHECK(out.View().ByteCount() > 3 && out.View().Data()[1] == ':');
#else
    CHECK(out.View().StartsWith("/"));
#endif

    CHECK(ShellProjectSwitch::MakeDescriptorPath(allocator, "", "Scene", out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ShellProjectSwitch::MakeDescriptorPath(allocator, "Games", "", out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(out.IsEmpty());
}

} // namespace shell_relaunch_tests_file
