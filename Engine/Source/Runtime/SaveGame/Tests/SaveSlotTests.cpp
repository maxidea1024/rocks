#include "SaveGameTestSupport.h"

using namespace rocks;
namespace save_slot_tests_file {

using namespace rocks::savegametest;

// 슬롯 이름 규칙 시험이다(Docs/Design/SaveGame.ko.md SV-D3).

TEST(SaveGame_SlotNameRules) {
    constexpr StringView Longest =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
    static_assert(Longest.ByteCount() == MaxSaveSlotNameBytes);
    constexpr StringView Accepted[] = {"Main",      "a",       "0",    "_",     "-",
                                       "Slot_01-b", "console", "com",  "com10", "coma",
                                       "lpt",       "nul1",    Longest};
    for (const StringView name : Accepted) {
        const auto key = SaveSlotKey::TryMake(SaveSlot{name});
        REQUIRE(key);
        CHECK(key.Value().Name() == name);
        CHECK(key.Value().User() == 0);
    }

    constexpr StringView Rejected[] = {
        "",
        " ",
        "a b",
        "a.b",
        ".",
        "..",
        "../a",
        "a/b",
        "a\\b",
        "C:",
        "a*",
        "a\n",
        "CON",
        "con",
        "Prn",
        "AUX",
        "nul",
        "COM0",
        "com1",
        "Com9",
        "LPT0",
        "lpt9",
        "\xED\x95\x9C", // 한
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-x"};
    for (const StringView name : Rejected) {
        const auto key = SaveSlotKey::TryMake(SaveSlot{name});
        REQUIRE(!key);
        CHECK(key.Error() == ErrorCode::InvalidArgument);
    }

    // 이름 가운데의 NUL도 글자로 본다.
    CHECK(!SaveSlotKey::TryMake(SaveSlot{StringView("a\0b", 3)}));
}

TEST(SaveGame_SlotIdentity) {
    CHECK(MakeKey("Main") == MakeKey("mAIN"));
    const SaveSlotKey main = MakeKey("Main");
    CHECK(main.FileStem() == "main");
    CHECK(!(MakeKey("Main") == MakeKey("Main2")));
    CHECK(!(MakeKey("Main") == MakeKey("Main", 1)));

    // 이름은 복사해 담으므로 넘긴 글자가 바뀌어도 그대로다.
    char text[] = "Quick";
    const SaveSlotKey key = MakeKey(StringView(text));
    text[0] = 'X';
    CHECK(key.Name() == "Quick");
}

} // namespace save_slot_tests_file
