#include "InspectorTestFixture.h"

#include "../Private/InspectorActorLayout.h"
#include "../Private/InspectorDefaultSections.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorViewState.h>
#include <Localization/Loc.h>

// 구획 단추의 표와 원본 몫 시험이다(Docs/Design/RocksStrata 29장 ST6d32): 등록 검사, 조상 타입과
// Actor 안 컴포넌트의 표, 단추 차례(General 먼저), 빈칸·대소문자를 가리지 않는 범주, 타입마다
// 기억하는 고름.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_section_tests_file {

using editor::InspectorCategorySection;
using editor::InspectorClassLayouts;
using editor::InspectorSource;
using editor::InspectorViewState;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorActor;

namespace {

constexpr StringView SectionsOwner = "SectionTests";
constexpr TextLiteral SectionTestName = Loc("SectionTests.Name", "Section");
constexpr StringView ActorCategories[] = {"a c t o r"};

uint64 RootCategory(const InspectorSource& source, StringView name) noexcept {
    for (uint32 index = 0; index < source.RootCount(); ++index) {
        if (Describe(source, source.RootKey(index)).displayName.text.SourcePattern() == name) {
            return source.RootKey(index);
        }
    }

    return 0;
}

} // namespace

TEST(InspectorSections_RegistrationChecksAndOwners) {
    SystemAllocator allocator;
    InspectorClassLayouts layouts(allocator);
    const InspectorCategorySection good{.type = "Actor",
                                        .section = "General",
                                        .name = SectionTestName,
                                        .categories = ActorCategories};
    InspectorCategorySection rows[] = {good, good};
    CHECK(layouts.RegisterSections({}, rows).Error() == ErrorCode::InvalidArgument);
    for (const StringView reserved : {StringView(), StringView("All"), StringView("Modified")}) {
        rows[1].section = reserved;
        CHECK(layouts.RegisterSections(SectionsOwner, rows).Error() == ErrorCode::InvalidArgument);
    }

    rows[1] = good;
    rows[1].categories = {};
    CHECK(layouts.RegisterSections(SectionsOwner, rows).Error() == ErrorCode::InvalidArgument);
    // 실패하면 하나도 더하지 않는다.
    CHECK(layouts.SectionCount() == 0);
    rows[1] = good;
    REQUIRE(layouts.RegisterSections(SectionsOwner, rows).IsOk());
    REQUIRE(editor::RegisterDefaultSections(layouts).IsOk());
    const usize total = layouts.SectionCount();
    CHECK(total > 2);
    CHECK(layouts.UnregisterOwner(SectionsOwner) == 2);
    CHECK(layouts.SectionCount() == total - 2);
}

TEST(InspectorSections_ListFollowsTypesAndRemembersTheChoice) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto actor = fixture.world->SpawnActor<InspectorActor>();
    REQUIRE(actor.IsOk());

    // 기준 타입은 Actor에서 파생되었다. 이름순으로 등록해도 General이 맨 앞이다.
    InspectorClassLayouts layouts(fixture.allocator);
    const InspectorCategorySection rows[] = {{.type = "Actor",
                                              .section = "Alpha",
                                              .name = SectionTestName,
                                              .categories = ActorCategories},
                                             {.type = "Actor",
                                              .section = "General",
                                              .name = SectionTestName,
                                              .categories = ActorCategories},
                                             {.type = "Component",
                                              .section = "Other",
                                              .name = SectionTestName,
                                              .categories = ActorCategories}};
    REQUIRE(layouts.RegisterSections(SectionsOwner, rows).IsOk());
    InspectorViewState state(fixture.allocator);
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    // 고름을 기억할 곳이 없으면 구획을 주지 않는다.
    CHECK(!source.OffersSections());
    source.SetViewState(&state);
    CHECK(source.OffersSections());
    const ObjectHandle targets[] = {actor.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 category = RootCategory(source, "Actor");
    REQUIRE(category != 0);
    Array<ui::PropertyGridSection> sections(fixture.allocator);
    REQUIRE(source.ListSections(sections).IsOk());
    REQUIRE(sections.Size() == 2);
    CHECK(sections[0].id == "General" && sections[1].id == "Alpha");
    CHECK(source.IsInSection(category, "General") && source.IsInSection(category, "Alpha"));
    CHECK(!source.IsInSection(category, "Other"));

    Array<String> chosen(fixture.allocator);
    String alpha(fixture.allocator);
    REQUIRE(alpha.TryAssign("Alpha").IsOk());
    REQUIRE(chosen.TryPushBack(Move(alpha)).IsOk());
    source.OnSectionsSelected(chosen.View());

    // 같은 기억을 쓰는 새 원본은 같은 타입에서 그 고름으로 시작한다.
    InspectorSource reopened(fixture.allocator);
    reopened.SetClassLayouts(&layouts);
    reopened.SetViewState(&state);
    REQUIRE(reopened.SetTargets(fixture.Targets(targets)).IsOk());
    Array<String> remembered(fixture.allocator);
    REQUIRE(reopened.SelectedSections(remembered).IsOk());
    REQUIRE(remembered.Size() == 1);
    CHECK(remembered[0].View() == "Alpha");
    source.OnSectionsSelected({});
    Array<String> none(fixture.allocator);
    REQUIRE(reopened.SelectedSections(none).IsOk());
    CHECK(none.IsEmpty());
}

} // namespace inspector_section_tests_file

#endif
