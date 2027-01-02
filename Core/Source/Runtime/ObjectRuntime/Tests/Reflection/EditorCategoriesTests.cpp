#include <Base/Compiler.h>
#include <ReflectionTestFixtures/EditorMetaFixture.generated.h>
#include <Core/Text/StringView.h>
#include <Object/EditorCategories.h>
#include <TestSupport/Test.h>

// 타입 편집 메타와 범주 목록 병합 시험이다(Docs/Design/EditorMetadata 2.9절 CU1d): MetaCompiler가
// 생성한 타입 블록(표시 문자열·병합한 목록·플래그)과 실행 병합 함수(MergeTypeCategories)가 UE UHT
// 규칙(UhtClass.cs MergeCategories·MergeShowCategories·PrioritizeCategories)대로 같은 결과를 내는지
// 본다.
using namespace rocks;
namespace editor_categories_tests_file {

namespace {

Span<const char> Text(const char* text) noexcept {
    usize length = 0;
    while (text[length] != '\0') {
        ++length;
    }

    return {text, length};
}

bool Is(Span<const char> value, const char* expected) noexcept {
    return StringView(value.Data(), value.Size()) == StringView(expected);
}

TypeEditorMeta Lists(const char* hide, const char* show, const char* expand, const char* collapse,
                     const char* prioritize, uint32 flags = 0) noexcept {
    TypeEditorMeta meta;
    meta.hideCategories = Text(hide);
    meta.showCategories = Text(show);
    meta.autoExpandCategories = Text(expand);
    meta.autoCollapseCategories = Text(collapse);
    meta.prioritizeCategories = Text(prioritize);
    meta.flags = flags;
    return meta;
}

} // namespace

#if ROCKS_WITH_EDITOR_DATA
// 생성 블록: 클래스·struct·enum 표시 문자열, 부모 목록, 파생 클래스의 병합 목록(MetaCompiler 병합).
TEST(EditorCategories_GeneratedTypeBlocks) {
    using reflection_fixture::EditorMetaChild;
    using reflection_fixture::EditorMetaEntry;
    using reflection_fixture::EditorMetaHolder;
    using reflection_fixture::EditorMetaMode;
    const TypeEditorMeta* holder = GeneratedType<EditorMetaHolder>::Schema().editor;
    REQUIRE(holder != nullptr);
    CHECK(Is(holder->displayName, "Editor Meta Holder"));
    CHECK(Is(holder->category, "Fixtures|Editor"));
    CHECK(Is(holder->help, "Holds every editor specifier."));
    CHECK(Is(holder->hideCategories, "Hidden;Base|Inner"));
    CHECK(Is(holder->autoExpandCategories, "Tuning"));
    CHECK(Is(holder->autoCollapseCategories, "Lists"));
    CHECK(Is(holder->prioritizeCategories, "Tuning"));
    CHECK(HasFlag(holder->flags, TypeEditFlags::HiddenInPicker));
    CHECK(HasFlag(holder->flags, TypeEditFlags::CollapseCategories));

    const TypeEditorMeta* child = GeneratedType<EditorMetaChild>::Schema().editor;
    REQUIRE(child != nullptr);
    CHECK(child->displayName.Size() == 0 && child->category.Size() == 0 && child->help.Size() == 0);
    CHECK(Is(child->hideCategories, "Base|Inner"));
    CHECK(Is(child->showCategories, "Base|Inner|Leaf"));
    CHECK(Is(child->autoExpandCategories, ""));
    CHECK(Is(child->autoCollapseCategories, "Tuning;Lists"));
    CHECK(Is(child->prioritizeCategories, "Tuning"));
    CHECK(child->flags == 0);

    // 실행 병합 함수도 목록은 같은 결과다(own = 파생 선언 목록). CollapseCategories는 이
    // 함수(스크립트 클래스)만 잇는다.
    MergedTypeCategories merged;
    REQUIRE(
        MergeTypeCategories(holder, Lists("", "Base|Inner|Leaf;Hidden", "", "Tuning", ""), merged));
    CHECK(Is(merged.meta.hideCategories, "Base|Inner"));
    CHECK(Is(merged.meta.showCategories, "Base|Inner|Leaf"));
    CHECK(Is(merged.meta.autoExpandCategories, ""));
    CHECK(Is(merged.meta.autoCollapseCategories, "Tuning;Lists"));
    CHECK(Is(merged.meta.prioritizeCategories, "Tuning"));
    CHECK(merged.meta.flags == static_cast<uint32>(TypeEditFlags::CollapseCategories));

    const TypeEditorMeta* entry = GeneratedType<EditorMetaEntry>::Schema().editor;
    REQUIRE(entry != nullptr);
    CHECK(Is(entry->displayName, "Editor Meta Entry") && Is(entry->category, "Fixtures"));
    const EnumEditorMeta* mode = GeneratedType<EditorMetaMode>::Schema().editor;
    REQUIRE(mode != nullptr);
    CHECK(Is(mode->displayName, "Editor Meta Mode"));
    CHECK(Is(mode->help, "How fast the fixture runs."));
}

// 필드 숨김·여러 줄(EditorMetadata 2.12절 규칙 9): 실행 병합(Sparks 하위)은 부모의 병합 목록을
// 그대로 잇고, own이 목록을 가지면 조용히 버리지 않고 거부한다.
TEST(EditorCategories_MergeInheritsFieldOverrides) {
    using reflection_fixture::EditorMetaHiding;
    const TypeEditorMeta* hiding = GeneratedType<EditorMetaHiding>::Schema().editor;
    REQUIRE(hiding != nullptr);
    REQUIRE(hiding->hiddenFields.Size() == 2 && hiding->multiLineFields.Size() == 1);
    MergedTypeCategories merged;
    REQUIRE(MergeTypeCategories(hiding, Lists("", "", "", "", ""), merged));
    CHECK(merged.meta.hiddenFields.Data() == hiding->hiddenFields.Data());
    CHECK(merged.meta.hiddenFields.Size() == 2);
    CHECK(merged.meta.multiLineFields.Data() == hiding->multiLineFields.Data());
    CHECK(merged.meta.multiLineFields.Size() == 1);

    TypeEditorMeta own = Lists("", "", "", "", "");
    own.hiddenFields = hiding->hiddenFields;
    CHECK(MergeTypeCategories(hiding, own, merged).Error() == ErrorCode::InvalidArgument);
    own.hiddenFields = {};
    own.multiLineFields = hiding->multiLineFields;
    CHECK(MergeTypeCategories(nullptr, own, merged).Error() == ErrorCode::InvalidArgument);
}
#endif

// UE 규칙 표: 숨김·보임(상위 경로가 숨겨졌을 때만 남음, 앞 항목을 지운 뒤 상태로 판정), 펼침·접힘
// 서로 빼기, 우선 범주는 비었을 때만 상속, NotPlaceable 상속·HiddenInPicker 비상속, 부모 없음.
TEST(EditorCategories_MergeFollowsUhtRules) {
    const TypeEditorMeta parent = Lists("A;B|C", "X|Y", "E1;E2", "C1;C2", "P1;P2",
                                        static_cast<uint32>(TypeEditFlags::NotPlaceable) |
                                            static_cast<uint32>(TypeEditFlags::HiddenInPicker) |
                                            static_cast<uint32>(TypeEditFlags::CollapseCategories));
    MergedTypeCategories merged;
    REQUIRE(MergeTypeCategories(&parent, Lists("D", "A;B|C|D", "C1", "E2", ""), merged));
    // 숨김: own D + 부모 A·B|C, 보임 A는 지움. B|C|D는 상위 B|C가 숨겨져 남음.
    CHECK(Is(merged.meta.hideCategories, "D;B|C"));
    CHECK(Is(merged.meta.showCategories, "X|Y;B|C|D"));
    CHECK(Is(merged.meta.autoExpandCategories, "C1;E1"));
    CHECK(Is(merged.meta.autoCollapseCategories, "E2;C2"));
    CHECK(Is(merged.meta.prioritizeCategories, "P1;P2"));
    CHECK(merged.meta.flags == (static_cast<uint32>(TypeEditFlags::NotPlaceable) |
                                static_cast<uint32>(TypeEditFlags::CollapseCategories)));

    // 선언 순서 목록은 상속하지 않고 own 것을 그대로 둔다(소비자가 조상 순서를 잇는다).
    TypeEditorMeta parentOrdered = parent;
    const Guid parentOrder[] = {Guid{1u, 1u}};
    parentOrdered.fieldOrder = {parentOrder, 1};
    TypeEditorMeta ownOrdered = Lists("", "", "", "", "");
    const Guid ownOrder[] = {Guid{2u, 2u}, Guid{3u, 3u}};
    ownOrdered.fieldOrder = {ownOrder, 2};
    MergedTypeCategories ordered;
    REQUIRE(MergeTypeCategories(&parentOrdered, ownOrdered, ordered));
    CHECK(ordered.meta.fieldOrder.Data() == ownOrder && ordered.meta.fieldOrder.Size() == 2);

    // 자기 우선 범주가 있으면 부모 것을 버린다. 부모 없음은 own 그대로다.
    MergedTypeCategories own;
    REQUIRE(MergeTypeCategories(nullptr, Lists("H", "", "", "", "P3"), own));
    CHECK(Is(own.meta.hideCategories, "H") && Is(own.meta.prioritizeCategories, "P3"));
    MergedTypeCategories priority;
    REQUIRE(MergeTypeCategories(&parent, Lists("", "", "", "", "P3"), priority));
    CHECK(Is(priority.meta.prioritizeCategories, "P3"));

    // 아무것도 다시 보이지 않는 보임 항목은 오류다(UE는 조용히 버린다): 숨김에 없고 상위 경로도
    // 숨겨지지 않음(Q|R), 앞 항목이 상위를 이미 풀어 남지 않음(A 뒤의 A|Z), 부모 없는 뿌리의 보임.
    CHECK(MergeTypeCategories(&parent, Lists("", "Q|R", "", "", ""), merged).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(MergeTypeCategories(&parent, Lists("", "A;A|Z", "", "", ""), merged).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(MergeTypeCategories(nullptr, Lists("", "X", "", "", ""), merged).Error() ==
          ErrorCode::InvalidArgument);

    // 중복 없이 합친다(부모 숨김에 이미 있는 own 항목).
    MergedTypeCategories unique;
    REQUIRE(MergeTypeCategories(&parent, Lists("A", "", "", "", ""), unique));
    CHECK(Is(unique.meta.hideCategories, "A;B|C"));
}

// 오류: 목록 문법(빈 항목·범주 경로 위반), own 반대 목록의 같은 항목, 병합 결과 한도 초과.
TEST(EditorCategories_MergeRejectsInvalidLists) {
    MergedTypeCategories merged;
    CHECK(MergeTypeCategories(nullptr, Lists("A;;B", "", "", "", ""), merged).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(MergeTypeCategories(nullptr, Lists("A| B", "", "", "", ""), merged).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(MergeTypeCategories(nullptr, Lists("A", "A", "", "", ""), merged).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(MergeTypeCategories(nullptr, Lists("", "", "E", "E", ""), merged).Error() ==
          ErrorCode::InvalidArgument);
    // ';'는 범주 경로에 쓸 수 없으므로 목록 구분자로만 읽힌다 — 빈 마디 경로 "|"는 문법 위반이다.
    const TypeEditorMeta badParent = Lists("|", "", "", "", "");
    CHECK(MergeTypeCategories(&badParent, Lists("", "", "", "", ""), merged).Error() ==
          ErrorCode::InvalidArgument);

    // 부모 숨김과 own 숨김을 합치면 1024 byte를 넘는다(각 600 byte 남짓의 서로 다른 항목).
    static char parentHide[MaxCategoryListBytes];
    static char ownHide[MaxCategoryListBytes];
    usize parentSize = 0;
    usize ownSize = 0;
    // 항목마다 다른 이름(앞 글자 + 번호 두 글자 + 채움 여섯 글자 = 9 byte)이다.
    const auto fill = [](char* buffer, usize& size, char prefix) noexcept {
        for (usize item = 0; item < 60; ++item) {
            if (size != 0) {
                buffer[size++] = ';';
            }

            buffer[size++] = prefix;
            buffer[size++] = static_cast<char>('a' + item / 26);
            buffer[size++] = static_cast<char>('a' + item % 26);
            for (usize pad = 0; pad < 6; ++pad) {
                buffer[size++] = 'x';
            }
        }
    };
    fill(parentHide, parentSize, 'P');
    fill(ownHide, ownSize, 'O');

    TypeEditorMeta big;
    big.hideCategories = Span<const char>(parentHide, parentSize);
    TypeEditorMeta ownBig;
    ownBig.hideCategories = Span<const char>(ownHide, ownSize);
    CHECK(MergeTypeCategories(&big, ownBig, merged).Error() == ErrorCode::CapacityExceeded);
}

} // namespace editor_categories_tests_file
