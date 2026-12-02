#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Colors/ColorThemeStore.h>

// 색 테마 저장소 시험이다(Docs/Design/UiToolkit 25.7절 — UE SColorThemes): 기본 테마, 테마 색
// 더하기(맨 앞 중복)·지우기·맨 앞으로·레이블, 최근 색(중복은 맨 앞으로·46개 한도), 만들기(" N")·
// 복제("{0} Copy", 레이블 포함)·이름 바꾸기(빈 이름·길이)·지우기(늘 최근 색·마지막이면 기본),
// JSON 왕복(파일 순서·현재 테마), JSON5 읽기, 근사 중복·최근 색 자르기, 손상 텍스트, 바뀜 콜백.

namespace rocks::ui {

TEST(ToolElements_ColorThemeStoreStartsWithADefaultThemeAndRecents) {
    SystemAllocator allocator;
    ColorThemeStore store(allocator);
    REQUIRE(store.ThemeCount() == 1);
    CHECK(store.Theme(0).name.View() == DefaultColorThemeName);
    CHECK(!store.CurrentTheme() && store.Recents().IsEmpty());
    // 최근 색에는 직접 더할 수 없다.
    CHECK(store.AddColor({0, 1, 1, 1}).Error() == ErrorCode::InvalidArgument);
}

TEST(ToolElements_ColorThemeStoreEditsThemeColors) {
    SystemAllocator allocator;
    ColorThemeStore store(allocator);
    int changes = 0;
    REQUIRE(store.AddOnChanged(Delegate<void()>::CreateLambda([&]() noexcept { ++changes; })));
    REQUIRE(store.SelectTheme(0));
    auto first = store.AddColor({0, 1, 1, 1});
    REQUIRE(first && first.Value());
    // 맨 앞과 같은 색(1e-4)은 더하지 않는다(UE AddNewColorBlock).
    auto again = store.AddColor({0.00001f, 1, 1, 1});
    REQUIRE(again);
    CHECK(!again.Value());
    REQUIRE(store.AddColor({120, 1, 1, 1}));
    REQUIRE(store.AddColor({240, 1, 1, 1}));
    const ColorTheme& theme = store.Theme(0);
    REQUIRE(theme.colors.Size() == 3);
    CHECK(theme.colors[0].hsv.r == 240 && theme.colors[2].hsv.r == 0);
    REQUIRE(store.SetColorLabel(0, 2, "Red"));
    REQUIRE(store.MoveColorToFront(0, 2));
    CHECK(theme.colors[0].hsv.r == 0 && theme.colors[0].label.View() == "Red");
    CHECK(theme.colors[1].hsv.r == 240);
    REQUIRE(store.RemoveColor(0, 1));
    CHECK(theme.colors.Size() == 2 && theme.colors[1].hsv.r == 120);
    CHECK(!store.RemoveColor(0, 9) && !store.SetColorLabel(5, 0, "x"));
    CHECK(changes > 0 && store.Revision() == static_cast<uint64>(changes));
}

TEST(ToolElements_ColorThemeStoreKeepsRecentsUniqueAndBounded) {
    SystemAllocator allocator;
    ColorThemeStore store(allocator);
    for (usize i = 0; i < MaxRecentColors + 5; ++i) {
        REQUIRE(store.AddRecent({static_cast<float>(i), 1, 1, 1}));
    }

    REQUIRE(store.Recents().Size() == MaxRecentColors);
    CHECK(store.Recents()[0].r == static_cast<float>(MaxRecentColors + 4));
    // 같은 색은 맨 앞으로 옮긴다(Rocks 결정).
    const float middle = store.Recents()[10].r;
    REQUIRE(store.AddRecent({middle, 1, 1, 1}));
    CHECK(store.Recents().Size() == MaxRecentColors && store.Recents()[0].r == middle);
    CHECK(store.Recents()[11].r != middle);
}

TEST(ToolElements_ColorThemeStoreCreatesDuplicatesRenamesAndDeletesThemes) {
    SystemAllocator allocator;
    ColorThemeStore store(allocator);
    auto created = store.CreateTheme();
    REQUIRE(created && created.Value() == 1);
    CHECK(store.Theme(1).name.View() == "New Theme 1" && store.CurrentTheme().Value() == 1);
    REQUIRE(store.AddColor({30, 1, 1, 1}));
    REQUIRE(store.SetColorLabel(1, 0, "Orange"));
    auto copy = store.DuplicateTheme(1);
    REQUIRE(copy && copy.Value() == 2);
    CHECK(store.Theme(2).name.View() == "New Theme 1 Copy");
    REQUIRE(store.Theme(2).colors.Size() == 1);
    CHECK(store.Theme(2).colors[0].label.View() == "Orange");
    REQUIRE(store.RenameTheme(2, "Warm"));
    CHECK(store.Theme(2).name.View() == "Warm");
    // 다른 테마와 같은 이름은 " N"을 붙인다(UE MakeUniqueThemeName). 자기 이름은 그대로다.
    REQUIRE(store.RenameTheme(1, "Warm"));
    CHECK(store.Theme(1).name.View() == "Warm 1");
    REQUIRE(store.RenameTheme(1, "Warm 1"));
    CHECK(store.Theme(1).name.View() == "Warm 1");
    CHECK(!store.RenameTheme(2, {}));
    char tooLong[MaxThemeNameLength + 2] = {};
    for (usize i = 0; i < MaxThemeNameLength + 1; ++i) {
        tooLong[i] = 'a';
    }

    CHECK(!store.RenameTheme(2, StringView(tooLong, MaxThemeNameLength + 1)));
    // 지우면 늘 최근 색으로 간다. 마지막 테마를 지우면 기본 테마를 만든다.
    REQUIRE(store.DeleteTheme(2));
    CHECK(!store.CurrentTheme() && store.ThemeCount() == 2);
    REQUIRE(store.DeleteTheme(1));
    REQUIRE(store.DeleteTheme(0));
    CHECK(store.ThemeCount() == 1 && store.Theme(0).name.View() == DefaultColorThemeName);
}

TEST(ToolElements_ColorThemeStoreRoundTripsJsonInFileOrder) {
    SystemAllocator allocator;
    ColorThemeStore store(allocator);
    REQUIRE(store.SelectTheme(0));
    REQUIRE(store.AddColor({10, 0.5f, 1, 1}));
    REQUIRE(store.AddColor({20, 0.5f, 1, 0.25f}));
    REQUIRE(store.SetColorLabel(0, 1, "Ten"));
    REQUIRE(store.CreateTheme());
    REQUIRE(store.RenameTheme(1, "Second"));
    REQUIRE(store.AddRecent({300, 1, 0.5f, 1}));
    String text(allocator);
    REQUIRE(store.Serialize(text));
    ColorThemeStore loaded(allocator);
    REQUIRE(loaded.Deserialize(text.View()));
    REQUIRE(loaded.ThemeCount() == 2);
    // 파일 순서 그대로다(UE는 맨 앞에 넣어 뒤집힌다).
    const ColorTheme& first = loaded.Theme(0);
    REQUIRE(first.colors.Size() == 2);
    CHECK(first.colors[0].hsv.r == 20 && first.colors[0].hsv.a == 0.25f);
    CHECK(first.colors[1].label.View() == "Ten");
    CHECK(loaded.Theme(1).name.View() == "Second" && loaded.CurrentTheme().Value() == 1);
    REQUIRE(loaded.Recents().Size() == 1);
    CHECK(loaded.Recents()[0].r == 300);
    CHECK(!loaded.HasUnsavedCorruptSource());
}

TEST(ToolElements_ColorThemeStoreReadsJson5DropsDuplicatesAndRejectsCorruptText) {
    SystemAllocator allocator;
    ColorThemeStore store(allocator);
    // JSON5(주석·끝 쉼표·따옴표 없는 키), 근사 중복은 버리고, 현재 테마가 없는 이름이면 최근
    // 색이다.
    constexpr StringView Json5 = R"({
        // hand edited
        version: 1, currentTheme: "Missing",
        themes: [{name: "A", colors: [{h: 1, s: 1, v: 1, a: 1, label: "x"},
                                      {h: 1.00001, s: 1, v: 1, a: 1},],},],
        recents: [],
    })";
    REQUIRE(store.Deserialize(Json5));
    REQUIRE(store.ThemeCount() == 1);
    CHECK(store.Theme(0).colors.Size() == 1 && !store.CurrentTheme());
    // 손상 텍스트·버전 다름은 CorruptData이고 기본 상태로 시작하며 원본 보존 표지를 켠다.
    CHECK(store.Deserialize("{ broken").Error() == ErrorCode::CorruptData);
    CHECK(store.HasUnsavedCorruptSource() && store.ThemeCount() == 1);
    CHECK(store.Theme(0).name.View() == DefaultColorThemeName);
    store.ClearCorruptSource();
    CHECK(store.Deserialize(R"({"version": 2, "themes": [], "recents": []})").Error() ==
          ErrorCode::CorruptData);
    CHECK(
        store
            .Deserialize(R"({"version": 1, "themes": [{"name": "", "colors": []}], "recents": []})")
            .Error() == ErrorCode::CorruptData);
    // 같은 이름의 테마 둘은 손상이다(현재 테마를 이름으로 찾는다).
    CHECK(store
              .Deserialize(R"({"version": 1, "themes": [{"name": "A", "colors": []},
                                                        {"name": "A", "colors": []}],
                               "recents": []})")
              .Error() == ErrorCode::CorruptData);
}

} // namespace rocks::ui
