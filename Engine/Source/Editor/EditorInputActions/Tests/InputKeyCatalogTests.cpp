#include "../Private/InputKeyCatalog.h"
#include "../Private/InputKeyLabels.h"
#include "InputEditTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Catalog.h>
#include <Localization/CodeTextId.h>
#include <Localization/CultureTag.h>
#include <TestSupport/NFailAllocator.h>

// 키 고르기 목록 시험이다(Docs/Design/InputActions 9.5절 — IA6c3): 모든 키가 한 번씩, 이름이 비지
// 않고 겹치지 않음, 분류와 차례, 표시 이름, 적힌 이름(빈 것·모르는 것), 검색 낱말과 따옴표, 번역한
// 이름의 검색, 할당 실패.
using namespace rocks;
using namespace rocks::input_edit_test;
using editor::InputKeyCatalog;
using editor::InputKeyCategory;
using editor::InputKeyCategoryName;
using editor::InputKeyCategoryOf;
using editor::InputKeyDisplayName;
using editor::InputKeyEntry;
using editor::InputKeySearch;
using editor::IsUnknownInputKeyName;
using editor::StoredInputKeyDisplayName;
namespace input_key_catalog_tests_file {

namespace {

constexpr uint32 MaxAttempts = 4096;

String Shown(const Text& text, Allocator& allocator) noexcept {
    String out(allocator);
    auto resolved = ResolveText(text, TextContextSnapshot::Source());
    CHECK(resolved && out.TryAssign(resolved.Value().value.View()));
    return out;
}

// 검색어에 맞는 첫 줄의 이름이다. 없으면 빈 값이다.
StringView FirstFound(const InputKeyCatalog& catalog, StringView text,
                      Allocator& allocator) noexcept {
    InputKeySearch search(allocator);
    Array<uint32> found(allocator);
    CHECK(search.TryAssign(text) && catalog.TryFind(search, found));
    return found.IsEmpty() ? StringView() : catalog.Entries()[found[0]].shown.View();
}

} // namespace

// 목록에는 모든 키가 한 번씩 있고(키보드의 번호 0인 Key::None만 빠진다) 비우는 항목이 하나 있다.
// 이름은 비지 않고 겹치지 않는다. 줄 번호로 다시 찾을 수 있다.
TEST(InputKeyCatalog_HasEveryKeyOnce) {
    SystemAllocator allocator;
    InputKeyCatalog catalog(allocator);
    CHECK(catalog.Entries().IsEmpty() && catalog.Find(input::InputKey{}) == 0);
    REQUIRE(catalog.TryBuild(TextContextSnapshot::Source()));
    const Span<const InputKeyEntry> entries = catalog.Entries();
    CHECK(entries.Size() == input::InputKeySlotCount);

    bool slots[input::InputKeySlotCount] = {};
    usize unbound = 0;
    for (usize index = 0; index < entries.Size(); ++index) {
        const InputKeyEntry& entry = entries[index];
        CHECK(catalog.Find(entry.key) == index);
        CHECK(entry.category == InputKeyCategoryOf(entry.key));
        CHECK(!entry.shown.IsEmpty() && entry.shown.View() == Shown(entry.name, allocator).View());
        for (usize other = 0; other < index; ++other) {
            CHECK(!EqualsIgnoringAsciiCase(entries[other].shown.View(), entry.shown.View()));
        }

        if (!entry.key.IsValid()) {
            ++unbound;
            continue;
        }

        const uint32 slot = input::InputKeySlot(entry.key);
        REQUIRE(slot < input::InputKeySlotCount);
        CHECK(!slots[slot]);
        slots[slot] = true;
    }

    CHECK(unbound == 1);
    usize missing = 0;
    for (const bool present : slots) {
        missing += present ? 0 : 1;
    }

    CHECK(missing == 1 && !slots[static_cast<uint32>(input::Key::None)]);
    // 다시 지어도 늘지 않는다.
    REQUIRE(catalog.TryBuild(TextContextSnapshot::Source()));
    CHECK(catalog.Entries().Size() == input::InputKeySlotCount);
    // 잘못된 키는 비우는 항목이다.
    const input::InputKey invalid{input::InputKeyKind::Touch, input::MaxTouches};
    CHECK(catalog.Find(invalid) == catalog.Entries().Size() - 1);
}

// 분류는 Gamepad·Keyboard·Mouse·Touch·Gesture 차례로 이어져 있고 비우는 항목이 맨 끝이다. 분류
// 안에서는 축이 버튼보다 앞이다.
TEST(InputKeyCatalog_CategoriesAreInOrder) {
    SystemAllocator allocator;
    InputKeyCatalog catalog(allocator);
    CHECK(catalog.EntriesOf(InputKeyCategory::Keyboard).IsEmpty());
    REQUIRE(catalog.TryBuild(TextContextSnapshot::Source()));
    const usize counts[editor::InputKeyCategoryCount] = {
        input::GamepadAxisKeyCount + input::GamepadButtonCount,
        input::KeyCount - 1,
        input::MouseAxisKeyCount + input::MouseButtonCount,
        input::MaxTouches,
        input::TouchGestureCount,
        1};
    const StringView names[editor::InputKeyCategoryCount] = {"Gamepad", "Keyboard", "Mouse",
                                                             "Touch",   "Gesture",  "None"};
    usize next = 0;
    for (uint32 index = 0; index < editor::InputKeyCategoryCount; ++index) {
        const auto category = static_cast<InputKeyCategory>(index);
        const Span<const InputKeyEntry> entries = catalog.EntriesOf(category);
        CHECK(entries.Size() == counts[index]);
        CHECK(entries.Data() == catalog.Entries().Data() + next);
        CHECK(Shown(InputKeyCategoryName(category), allocator).View() == names[index]);
        bool buttons = false;
        for (const InputKeyEntry& entry : entries) {
            CHECK(entry.category == category);
            CHECK(!buttons || !entry.key.IsAxis());
            buttons = buttons || !entry.key.IsAxis();
        }

        next += entries.Size();
    }

    CHECK(next == catalog.Entries().Size());
    CHECK(catalog.EntriesOf(InputKeyCategory::Count).IsEmpty());
}

TEST(InputKeyLabels_FollowUnrealNames) {
    SystemAllocator allocator;
    struct Case {
        input::InputKey key;
        const char* name;
    };

    const Case cases[] = {
        {input::InputKey::FromKey(input::Key::Space), "Space Bar"},
        {input::InputKey::FromMouseButton(input::MouseButton::Left), "Left Mouse Button"},
        {input::InputKey::FromMouseAxis(input::MouseAxisKey::MouseX), "Mouse X"},
        {input::InputKey::FromMouseAxis(input::MouseAxisKey::MouseY), "Mouse Y"},
        {input::InputKey::FromMouseAxis(input::MouseAxisKey::MouseWheel), "Mouse Wheel Axis"},
        {input::InputKey::FromMouseAxis(input::MouseAxisKey::MouseXY), "Mouse XY 2D-Axis"},
        {input::InputKey::FromGamepadButton(input::GamepadButton::South),
         "Gamepad Face Button Bottom"},
        {input::InputKey::FromGamepadAxis(input::GamepadAxisKey::LeftX),
         "Gamepad Left Thumbstick X-Axis"},
        {input::InputKey::FromGamepadAxis(input::GamepadAxisKey::RightY),
         "Gamepad Right Thumbstick Y-Axis"},
        {input::InputKey::FromGamepadAxis(input::GamepadAxisKey::RightTrigger),
         "Gamepad Right Trigger Axis"},
        {input::InputKey::FromGamepadAxis(input::GamepadAxisKey::LeftStick),
         "Gamepad Left Thumbstick 2D-Axis"},
        {input::InputKey::FromTouch(0), "Touch 1"},
        {input::InputKey::FromTouch(input::MaxTouches - 1), "Touch 10"},
        {input::InputKey::FromGesture(input::TouchGesture::Pinch), "Pinch"},
        {input::InputKey::FromGesture(input::TouchGesture::Flick), "Flick"},
        {input::InputKey{}, "None"},
        {input::InputKey::FromTouch(input::MaxTouches), "None"},
    };
    for (const Case& item : cases) {
        CHECK(Shown(InputKeyDisplayName(item.key), allocator).View() == StringView(item.name));
    }
}

// 적힌 이름: 아는 이름은 표시 이름(대소문자를 가리지 않는다), 빈 이름은 "None", 모르는 이름은 글자
// 그대로다. "None"이라는 글자는 평가기가 모르는 이름이다.
TEST(InputKeyLabels_StoredNames) {
    SystemAllocator allocator;
    struct Case {
        const char* stored;
        const char* shown;
        bool unknown;
    };

    const Case cases[] = {{"SpaceBar", "Space Bar", false},
                          {"spacebar", "Space Bar", false},
                          {"Gamepad_Left2D", "Gamepad Left Thumbstick 2D-Axis", false},
                          {"Touch3", "Touch 3", false},
                          {"", "None", false},
                          {"None", "None", true},
                          {"Vive_Left_Grip_Click", "Vive_Left_Grip_Click", true},
                          {"SpaceBar ", "SpaceBar ", true}};
    for (const Case& item : cases) {
        CHECK(IsUnknownInputKeyName(item.stored) == item.unknown);
        CHECK(Shown(StoredInputKeyDisplayName(item.stored), allocator).View() ==
              StringView(item.shown));
    }
}

// 낱말은 모두 들어 있어야 하고 차례는 상관없다. 따옴표는 공백까지 한 낱말로 묶고, 닫지 않은
// 따옴표는 끝까지다.
TEST(InputKeySearch_WordsAndQuotes) {
    SystemAllocator allocator;
    struct Case {
        const char* text;
        const char* name;
        bool matches;
    };

    const Case cases[] = {
        {"", "Space Bar", true},
        {"  \t ", "Space Bar", true},
        {"\"\"", "Space Bar", true},
        {"space", "Space Bar", true},
        {"BAR space", "Space Bar", true},
        {"pace ba", "Space Bar", true},
        {"space x", "Space Bar", false},
        {"\"space bar\"", "Space Bar", true},
        {"\"bar space\"", "Space Bar", false},
        {"\"space  bar\"", "Space Bar", false},
        {"left \"face button\"", "Gamepad Face Button Left", true},
        {"\"button left\" \"pad face\"", "Gamepad Face Button Left", true},
        {"\"left button\" gamepad", "Gamepad Face Button Left", false},
        {"left\"face button\"", "Gamepad Face Button Left", true},
        {"\"face button", "Gamepad Face Button Left", true},
        {"\"left face", "Gamepad Face Button Left", false},
        {"\"", "Space Bar", true},
        {"num +", "Num +", true},
    };
    for (const Case& item : cases) {
        InputKeySearch search(allocator);
        REQUIRE(search.TryAssign(item.text));
        CHECK(search.Matches(item.name) == item.matches);
    }

    InputKeySearch search(allocator);
    CHECK(search.IsEmpty());
    REQUIRE(search.TryAssign("space"));
    CHECK(!search.IsEmpty() && !search.Matches("Enter"));
    // 다시 넣으면 전의 낱말은 남지 않는다.
    REQUIRE(search.TryAssign("\" \""));
    CHECK(!search.IsEmpty() && search.Matches("Space Bar") && !search.Matches("Enter"));
    REQUIRE(search.TryAssign(" "));
    CHECK(search.IsEmpty() && search.Matches("Enter"));
}

// 빈 검색은 모두이고, 결과는 목록 차례다. 첫 결과가 Enter로 고를 키다.
TEST(InputKeyCatalog_FindsInListOrder) {
    SystemAllocator allocator;
    InputKeyCatalog catalog(allocator);
    REQUIRE(catalog.TryBuild(TextContextSnapshot::Source()));
    InputKeySearch search(allocator);
    Array<uint32> found(allocator);
    REQUIRE(catalog.TryFind(search, found));
    REQUIRE(found.Size() == catalog.Entries().Size());
    for (usize index = 0; index < found.Size(); ++index) {
        CHECK(found[index] == index);
    }

    REQUIRE(search.TryAssign("left thumbstick"));
    REQUIRE(catalog.TryFind(search, found));
    const StringView sticks[] = {"Gamepad Left Thumbstick X-Axis", "Gamepad Left Thumbstick Y-Axis",
                                 "Gamepad Left Thumbstick 2D-Axis",
                                 "Gamepad Left Thumbstick Button"};
    REQUIRE(found.Size() == 4);
    for (usize index = 0; index < found.Size(); ++index) {
        CHECK(catalog.Entries()[found[index]].shown.View() == sticks[index]);
    }

    // 낱말 가운데도 맞으므로 "space"는 목록에서 앞선 Backspace가 먼저다(UE와 같다).
    CHECK(FirstFound(catalog, "space", allocator) == "Backspace");
    CHECK(FirstFound(catalog, "space bar", allocator) == "Space Bar");
    CHECK(FirstFound(catalog, "none", allocator) == "None");
    CHECK(FirstFound(catalog, "touch 10", allocator) == "Touch 10");
    CHECK(FirstFound(catalog, "no such key", allocator).IsEmpty());
    // 분류 이름으로는 찾지 않는다(이름에 든 글자만 본다).
    CHECK(FirstFound(catalog, "keyboard", allocator).IsEmpty());
}

// 이름은 지은 언어로 풀리고 검색도 그 이름을 본다. 번역이 없는 이름은 원문이다.
TEST(InputKeyCatalog_SearchesTranslatedNames) {
    SystemAllocator allocator;
    const CatalogEntry entries[] = {
        {CodeKeyTextId("InputKey.MouseAxis.X"), CodeTextSourceRevision("Mouse X"), "Maus X"}};
    auto catalogText = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
    auto culture = CultureTag::Parse("de");
    REQUIRE(catalogText && culture);
    auto context = TextContextSnapshot::Create(
        culture.Value(), Span<const CatalogSnapshot>(&catalogText.Value(), 1));
    REQUIRE(context);

    InputKeyCatalog catalog(allocator);
    REQUIRE(catalog.TryBuild(TextContextSnapshot::Source()));
    CHECK(FirstFound(catalog, "maus", allocator).IsEmpty());
    REQUIRE(catalog.TryBuild(context.Value()));
    CHECK(FirstFound(catalog, "maus", allocator) == "Maus X");
    CHECK(FirstFound(catalog, "\"mouse x\"", allocator) == "Mouse XY 2D-Axis");
    CHECK(FirstFound(catalog, "\"mouse y\"", allocator) == "Mouse Y");
}

// N번째 할당 실패: 짓기·검색어·찾기는 OutOfMemory이고 전의 내용이 그대로다.
TEST(InputKeyCatalog_AllocationFailuresKeepState) {
    SystemAllocator allocator;
    bool done = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts && !done; ++attempt) {
        test::NFailAllocator failing(allocator);
        InputKeyCatalog catalog(failing);
        failing.FailOnAttempt(attempt);
        auto built = catalog.TryBuild(TextContextSnapshot::Source());
        done = built.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || (built.Error() == ErrorCode::OutOfMemory && catalog.Entries().IsEmpty()));
    }

    CHECK(done && failures > 0);

    InputKeyCatalog catalog(allocator);
    REQUIRE(catalog.TryBuild(TextContextSnapshot::Source()));
    done = false;
    failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts && !done; ++attempt) {
        test::NFailAllocator failing(allocator);
        InputKeySearch search(failing);
        REQUIRE(search.TryAssign("space"));
        failing.FailOnAttempt(attempt);
        auto assigned =
            search.TryAssign("a name longer than any inline string storage \"left button\"");
        done = assigned.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || assigned.Error() == ErrorCode::OutOfMemory);
        CHECK(search.Matches("Space Bar") == !done);
    }

    CHECK(done && failures > 0);

    done = false;
    failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts && !done; ++attempt) {
        test::NFailAllocator failing(allocator);
        InputKeySearch search(allocator);
        Array<uint32> found(failing);
        REQUIRE(found.TryPushBack(7));
        failing.FailOnAttempt(attempt);
        auto result = catalog.TryFind(search, found);
        done = result.IsOk();
        failures += done ? 0 : 1;
        CHECK(done ||
              (result.Error() == ErrorCode::OutOfMemory && found.Size() == 1 && found[0] == 7));
    }

    CHECK(done && failures > 0);
}

} // namespace input_key_catalog_tests_file
