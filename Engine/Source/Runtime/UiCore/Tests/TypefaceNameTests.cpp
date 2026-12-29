#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Private/Styles/TypefaceNameTable.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks::test::typeface_name_tests_file {

// 이름 있는 typeface의 번호 테이블과 글꼴 에셋 키의 시험이다(Docs/Design/UiToolkit 53.21.3절).

namespace {

using ui::Typeface;
using ui::detail::TypefaceNameTable;

constexpr usize ThreadCount = 4;
constexpr usize SharedNameCount = 5;
constexpr StringView SharedNames[SharedNameCount] = {"Heading", "Caption", "Numbers", "Quote",
                                                     "Signature"};

struct NameWork {
    TypefaceNameTable* table = nullptr;
    usize firstName = 0;
    Typeface found[SharedNameCount] = {};
    bool failed = false;
};

// 이름을 스레드마다 다른 차례로 넣는다.
void AddSharedNames(void* context) noexcept {
    auto& work = *static_cast<NameWork*>(context);
    for (usize step = 0; step < SharedNameCount; ++step) {
        const usize index = (work.firstName + step) % SharedNameCount;
        auto found = work.table->FindOrAdd(SharedNames[index]);
        if (!found) {
            work.failed = true;
            return;
        }

        work.found[index] = found.Value();
    }
}

} // namespace

TEST(UiCore_TypefaceNamesFindTheEnumerators) {
    SystemAllocator allocator;
    TypefaceNameTable table(allocator);
    for (uint32 value = 0; value < static_cast<uint32>(Typeface::First); ++value) {
        const auto typeface = static_cast<Typeface>(value);
        auto found = table.FindOrAdd(ui::TypefaceName(typeface));
        REQUIRE(found);
        CHECK(found.Value() == typeface);
    }

    auto lower = table.FindOrAdd("boldcondensed");
    REQUIRE(lower);
    CHECK(lower.Value() == Typeface::BoldCondensed);

    // None과 빈 문자열은 이름을 정하지 않은 것이다.
    for (const StringView name : {StringView(), StringView("None"), StringView("none")}) {
        auto none = table.FindOrAdd(name);
        REQUIRE(none);
        CHECK(none.Value() == Typeface::First);
    }

    CHECK(ui::TypefaceName(Typeface::First).ByteCount() == 0);
}

TEST(UiCore_TypefaceNamesGiveOneNumberPerName) {
    SystemAllocator allocator;
    TypefaceNameTable table(allocator);
    auto heading = table.FindOrAdd("Heading");
    auto caption = table.FindOrAdd("Caption");
    auto again = table.FindOrAdd("HEADING");
    REQUIRE(heading);
    REQUIRE(caption);
    REQUIRE(again);
    CHECK(heading.Value() != caption.Value());
    CHECK(again.Value() == heading.Value());
    CHECK(static_cast<uint32>(heading.Value()) == TypefaceNameTable::FirstNumber);

    // 이름은 처음 넣은 표기로 남고, 이름이 늘어도 옮기지 않는다.
    bool found = false;
    const StringView kept = table.Find(heading.Value(), found);
    REQUIRE(found);
    const char* const address = kept.Data();
    for (const StringView name : {StringView("A1x"), StringView("B1x"), StringView("C1x"),
                                  StringView("D1x"), StringView("E1x"), StringView("F1x"),
                                  StringView("G1x"), StringView("H1x"), StringView("I1x")}) {
        CHECK(static_cast<bool>(table.FindOrAdd(name)));
    }

    CHECK(table.Find(heading.Value(), found).Data() == address);
    CHECK(kept == "Heading");

    // 준 적 없는 번호와 열거자는 테이블에 없다.
    CHECK(table.Find(static_cast<Typeface>(0xFFFF), found).ByteCount() == 0 && !found);
    CHECK(table.Find(Typeface::Bold, found).ByteCount() == 0 && !found);
}

TEST(UiCore_TypefaceNamesRejectWithoutChanging) {
    SystemAllocator system;
    NFailAllocator allocator(system);
    TypefaceNameTable table(allocator, 2);
    CHECK(table.FindOrAdd("\xFF").Error() == ErrorCode::InvalidArgument);

    // 할당이 어디에서 실패해도 다음 시도가 같은 번호를 받는다.
    constexpr StringView LongName = "A typeface name that does not fit in a small string buffer";
    uint64 attempt = 1;
    for (;; ++attempt) {
        allocator.FailOnAttempt(attempt);
        auto added = table.FindOrAdd(LongName);
        if (added) {
            CHECK(static_cast<uint32>(added.Value()) == TypefaceNameTable::FirstNumber);
            break;
        }

        CHECK(added.Error() == ErrorCode::OutOfMemory);
    }

    allocator.DisableFailure();
    CHECK(attempt > 1);
    CHECK(static_cast<bool>(table.FindOrAdd("Second")));
    CHECK(table.FindOrAdd("Third").Error() == ErrorCode::CapacityExceeded);
    // 가득 차도 있는 이름은 찾는다.
    CHECK(static_cast<bool>(table.FindOrAdd("second")));
}

TEST(UiCore_TypefaceNamesAgreeAcrossThreads) {
    SystemAllocator allocator;
    TypefaceNameTable table(allocator);
    NameWork work[ThreadCount];
    platform::Thread threads[ThreadCount];
    usize started = 0;
    for (; started < ThreadCount; ++started) {
        work[started].table = &table;
        work[started].firstName = started;
        if (threads[started].Start(&AddSharedNames, &work[started]) !=
            platform::ThreadStatus::Success) {
            break;
        }
    }

    for (usize index = 0; index < started; ++index) {
        CHECK(threads[index].Join() == platform::ThreadStatus::Success);
    }

    REQUIRE(started == ThreadCount);
    for (usize name = 0; name < SharedNameCount; ++name) {
        bool found = false;
        CHECK(table.Find(work[0].found[name], found) == SharedNames[name]);
        for (const NameWork& other : work) {
            CHECK(!other.failed);
            CHECK(other.found[name] == work[0].found[name]);
        }
    }
}

TEST(UiCore_FindOrAddTypefaceNamesTheProcessTable) {
    auto added = ui::FindOrAddTypeface("UiCoreTestTypeface");
    REQUIRE(added);
    CHECK(ui::TypefaceName(added.Value()) == "UiCoreTestTypeface");
    auto again = ui::FindOrAddTypeface("uicoretesttypeface");
    REQUIRE(again);
    CHECK(again.Value() == added.Value());
    // 준 적 없는 번호는 지금까지처럼 Regular다.
    CHECK(ui::TypefaceName(static_cast<Typeface>(0xFFFF)) == "Regular");
}

TEST(UiCore_FontStyleAssetTakesPartInShaping) {
    const ui::FontStyle plain{};
    CHECK(plain.font.IsNull());
    ui::FontStyle asset = plain;
    asset.font = ui::UiAssetKey{Guid{1, 2}};
    CHECK(asset != plain);
    CHECK(!asset.SameShaping(plain));
    CHECK(asset.SameShaping(asset));
}

} // namespace rocks::test::typeface_name_tests_file
