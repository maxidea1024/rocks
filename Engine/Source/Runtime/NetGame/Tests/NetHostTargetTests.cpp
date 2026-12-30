#include "../Private/NetHostTarget.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

namespace rocks::net::net_host_target_tests_file {

TEST(NetHostTarget_ReleasedGamesDoNotHost) {
    using build::TargetType;
    for (const bool isRelease : {false, true}) {
        CHECK(MayHostGame(TargetType::Server, isRelease));
        CHECK(MayHostGame(TargetType::Editor, isRelease));
        CHECK(MayHostGame(TargetType::Program, isRelease));
        CHECK(!MayHostGame(TargetType::Client, isRelease));
        CHECK(MayHostGame(TargetType::Game, isRelease) == !isRelease);
    }
}

} // namespace rocks::net::net_host_target_tests_file
