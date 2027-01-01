#include "../Private/Shell/ShellCaptureRequests.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

namespace {

using namespace rocks;
using rocks::editor::ParseCaptureRequest;

TEST(ShellCaptureRequests_NameIsTrimmed) {
    const auto plain = ParseCaptureRequest("menu-2_b");
    CHECK(plain && plain.Value() == "menu-2_b");
    const auto spaced = ParseCaptureRequest(" \tchat\r\n");
    CHECK(spaced && spaced.Value() == "chat");
}

TEST(ShellCaptureRequests_RejectsOtherNames) {
    for (const char* text : {"", " \n", "a b", "../a", "a/b", "a\\b", "a.ppm", "C:a"}) {
        CHECK(!ParseCaptureRequest(text));
    }

    char longest[65];
    for (char& value : longest) {
        value = 'a';
    }

    CHECK(ParseCaptureRequest(StringView(longest, 64)));
    CHECK(!ParseCaptureRequest(StringView(longest, 65)));
}

} // namespace
