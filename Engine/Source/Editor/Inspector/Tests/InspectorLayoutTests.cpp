#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorClassLayout.h>

// Inspector 클래스 배치 시험이다(Docs/Design/RocksStrata 29장 ST6d 세부 2 — 창 없이): 범주
// 우선순위(Important 맨 앞·Uncommon 맨 뒤, 같은 우선순위는 지금 순서), 필드 숨김(FlattenStruct
// 멤버 포함), 파생 타입 배치가 부모 뒤에 적용(범주 숨김·우선순위 덮기), 오류 배치는 버리고 다른
// 배치는 적용, owner 지우기 뒤 기본 배치, 등록 규칙(재등록·잘못된 인자), 작성기 규칙(빈 이름·기록
// 상한).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_layout_tests_file {

using editor::InspectorCategoryPriority;
using editor::InspectorClassLayoutCall;
using editor::InspectorClassLayouts;
using editor::InspectorLayoutBuilder;
using editor::InspectorSource;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using world_fixture::InspectorProbeChildComponent;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr StringView LayoutOwner = "LayoutTests";
constexpr StringView OtherOwner = "LayoutTestsOther";

// names("a,b,c")에서 first를 맨 앞, last(비면 없음)를 맨 뒤로 옮긴 목록이다(나머지는 그 순서 —
// 같은 우선순위 안의 안정 정렬).
void Moved(StringView names, StringView first, StringView last, String& out) noexcept {
    out.Clear();
    CHECK(out.TryAppend(first).IsOk());
    usize start = 0;
    while (start <= names.ByteCount()) {
        usize end = start;
        while (end < names.ByteCount() && names.Data()[end] != ',') {
            ++end;
        }

        const StringView item = names.SliceBytes(start, end - start);
        if (item != first && item != last) {
            CHECK(out.TryAppend(",").IsOk());
            CHECK(out.TryAppend(item).IsOk());
        }

        start = end + 1;
    }

    if (!last.IsEmpty()) {
        CHECK(out.TryAppend(",").IsOk());
        CHECK(out.TryAppend(last).IsOk());
    }
}

// 루트 표시 이름을 차례로 이어 붙인다("a,b,c").
void RootNames(const InspectorSource& source, String& out) noexcept {
    out.Clear();
    for (uint32 index = 0; index < source.RootCount(); ++index) {
        if (index != 0) {
            CHECK(out.TryAppend(",").IsOk());
        }

        CHECK(
            out.TryAppend(Describe(source, source.RootKey(index)).displayName.text.SourcePattern())
                .IsOk());
    }
}

uint64 RootNamed(const InspectorSource& source, StringView name) noexcept {
    for (uint32 index = 0; index < source.RootCount(); ++index) {
        if (Describe(source, source.RootKey(index)).displayName.text.SourcePattern() == name) {
            return source.RootKey(index);
        }
    }

    return 0;
}

// 배치 함수가 본 작성기 상태다(함수 포인터라 파일 안 저장소).
TypeId layoutSeenBase{};
usize layoutSeenTargets = 0;
ErrorCode layoutEmptyName = ErrorCode::None;
ErrorCode layoutOverflow = ErrorCode::None;

Result<void> LayoutProbe(InspectorLayoutBuilder& layout) noexcept {
    layoutSeenBase = layout.BaseType().Id();
    layoutSeenTargets = layout.Targets().Size();
    if (auto edited = layout.EditCategory("Rendering", InspectorCategoryPriority::Important);
        !edited) {
        return edited;
    }

    if (auto edited = layout.EditCategory("Behavior", InspectorCategoryPriority::Uncommon);
        !edited) {
        return edited;
    }

    if (auto hidden = layout.HideField("speed"); !hidden) {
        return hidden;
    }

    return layout.HideField("tint");
}

Result<void> LayoutChild(InspectorLayoutBuilder& layout) noexcept {
    if (auto hidden = layout.HideCategory("Child"); !hidden) {
        return hidden;
    }

    // 부모 배치(Rendering Important)를 덮는다 — 파생 배치가 뒤에 불린다.
    return layout.EditCategory("Rendering", InspectorCategoryPriority::Uncommon);
}

// 범주를 숨기고 실패한다(그 기록은 버려진다).
Result<void> LayoutFailing(InspectorLayoutBuilder& layout) noexcept {
    if (auto hidden = layout.HideCategory("Behavior"); !hidden) {
        return hidden;
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 범주 표시 이름을 준다(LZ5a3d — UE EditCategory NewLocalizedDisplayName).
Result<void> LayoutNamedRendering(InspectorLayoutBuilder& layout) noexcept {
    return layout.EditCategory("Rendering", InspectorCategoryPriority::Important,
                               Text::FromValue("Look"));
}

// 우선순위만 바꾼다(부모가 준 표시 이름은 그대로다).
Result<void> LayoutChildPriorityOnly(InspectorLayoutBuilder& layout) noexcept {
    return layout.EditCategory("Rendering", InspectorCategoryPriority::Uncommon);
}

// 파생 배치도 표시 이름을 준다(뒤에 불리므로 이긴다).
Result<void> LayoutChildNamedRendering(InspectorLayoutBuilder& layout) noexcept {
    return layout.EditCategory("Rendering", InspectorCategoryPriority::Uncommon,
                               Text::FromValue("Feel"));
}

// 표시 이름을 주고 실패한다(그 기록은 버려진다 — 부모 이름이 남는다).
Result<void> LayoutChildNamedFailing(InspectorLayoutBuilder& layout) noexcept {
    if (auto named = layout.EditCategory("Rendering", InspectorCategoryPriority::Uncommon,
                                         Text::FromValue("Broken"));
        !named) {
        return named;
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> LayoutRenderingFirst(InspectorLayoutBuilder& layout) noexcept {
    return layout.EditCategory("Rendering", InspectorCategoryPriority::Important);
}

// 빈 이름과 기록 상한을 본다(상한까지 남긴 기록은 없는 필드라 행에 영향이 없다).
Result<void> LayoutLimits(InspectorLayoutBuilder& layout) noexcept {
    layoutEmptyName = ErrorCode::None;
    if (auto empty = layout.HideField(""); !empty) {
        layoutEmptyName = empty.Error();
    }

    layoutOverflow = ErrorCode::None;
    for (usize index = 0; index <= editor::InspectorMaxLayoutEdits; ++index) {
        if (auto hidden = layout.HideField("noSuchField"); !hidden) {
            layoutOverflow = hidden.Error();
            break;
        }
    }

    return Result<void>::Success();
}

} // namespace

// 배치가 준 범주 표시 이름이 범주 행 이름이고, 이름 없이 우선순위만 바꾼 파생 배치는 그 이름을
// 지우지 않는다. 배치가 없으면 범주 메타데이터 Text다(Docs/Design/Localization 6.2절 LZ5a3d).
TEST(InspectorLayout_CategoryDisplayName) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeChildComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 plain = source.FindKey("InspectorProbeChildComponent/Rendering");
    REQUIRE(plain != 0);
    CHECK(Describe(source, plain).displayName.text.SourcePattern() == StringView("Rendering"));

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(layouts
                .Register(GeneratedType<InspectorProbeComponent>::Id(), LayoutOwner,
                          &LayoutNamedRendering)
                .IsOk());
    REQUIRE(layouts
                .Register(GeneratedType<InspectorProbeChildComponent>::Id(), LayoutOwner,
                          &LayoutChildPriorityOnly)
                .IsOk());
    source.SetClassLayouts(&layouts);
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 named = source.FindKey("InspectorProbeChildComponent/Rendering");
    REQUIRE(named != 0);
    const ui::PropertyGridItem item = Describe(source, named);
    CHECK(item.kind == ui::PropertyGridItemKind::Category);
    CHECK(item.displayName.text.SourcePattern() == StringView("Look"));
    // 묶음 찾기·펼침 저장은 범주 경로 그대로다.
    CHECK(item.persistId == StringView("InspectorProbeChildComponent/Rendering"));
    // 우선순위는 파생 배치(Uncommon)다 — Rendering이 맨 뒤다.
    CHECK(source.RootKey(source.RootCount() - 1) == named);
    CHECK(layouts.UnregisterOwner(LayoutOwner) == 2u);

    // 두 배치가 모두 이름을 주면 뒤(파생) 배치가 이긴다.
    REQUIRE(layouts
                .Register(GeneratedType<InspectorProbeComponent>::Id(), LayoutOwner,
                          &LayoutNamedRendering)
                .IsOk());
    REQUIRE(layouts
                .Register(GeneratedType<InspectorProbeChildComponent>::Id(), LayoutOwner,
                          &LayoutChildNamedRendering)
                .IsOk());
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 renamed = source.FindKey("InspectorProbeChildComponent/Rendering");
    REQUIRE(renamed != 0);
    CHECK(Describe(source, renamed).displayName.text.SourcePattern() == StringView("Feel"));
    CHECK(layouts.UnregisterOwner(LayoutOwner) == 2u);

    // 실패한 배치가 준 이름은 기록과 함께 버려진다(Warning) — 부모 이름이 남는다.
    REQUIRE(layouts
                .Register(GeneratedType<InspectorProbeComponent>::Id(), LayoutOwner,
                          &LayoutNamedRendering)
                .IsOk());
    REQUIRE(layouts
                .Register(GeneratedType<InspectorProbeChildComponent>::Id(), LayoutOwner,
                          &LayoutChildNamedFailing)
                .IsOk());
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 kept = source.FindKey("InspectorProbeChildComponent/Rendering");
    REQUIRE(kept != 0);
    CHECK(Describe(source, kept).displayName.text.SourcePattern() == StringView("Look"));
    CHECK(layouts.UnregisterOwner(LayoutOwner) == 2u);
}

TEST(InspectorLayout_PriorityAndHiddenFields) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    // 배치가 없으면 기본 순서다(PrioritizeCategories Behavior, 그 뒤 처음 나온 순서).
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    String defaults(fixture.allocator);
    RootNames(source, defaults);
    REQUIRE(source.RootCount() > 2u);
    CHECK(Describe(source, source.RootKey(0)).displayName.text.SourcePattern() ==
          StringView("Behavior"));
    CHECK(Describe(source, source.RootKey(1)).displayName.text.SourcePattern() !=
          StringView("Rendering"));

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(
        layouts.Register(GeneratedType<InspectorProbeComponent>::Id(), LayoutOwner, &LayoutProbe)
            .IsOk());
    CHECK(layouts.Size() == 1u);
    source.SetClassLayouts(&layouts);
    layoutSeenBase = TypeId{};
    layoutSeenTargets = 0;
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(layoutSeenBase == GeneratedType<InspectorProbeComponent>::Id());
    CHECK(layoutSeenTargets == 1u);

    // Rendering(Important) 맨 앞, 다른 범주(Default)는 기본 순서 그대로, Behavior(Uncommon) 맨 뒤.
    String names(fixture.allocator);
    String expected(fixture.allocator);
    RootNames(source, names);
    Moved(defaults.View(), "Rendering", "Behavior", expected);
    CHECK(names.View() == expected.View());
    // speed 숨김, 다른 Behavior 필드는 있다. FlattenStruct tint는 올린 멤버까지 숨는다.
    CHECK(source.FindKey("InspectorProbeComponent/Behavior/speed") == 0);
    CHECK(source.FindKey("InspectorProbeComponent/Behavior/acceleration") != 0);
    CHECK(source.FindKey("InspectorProbeComponent/Rendering/tint/red") == 0);
    CHECK(source.FindKey("InspectorProbeComponent/Rendering/brightness") != 0);

    // owner를 지우면 다음 짓기는 기본 배치다.
    CHECK(layouts.UnregisterOwner(LayoutOwner) == 1u);
    CHECK(layouts.Size() == 0u);
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    RootNames(source, names);
    CHECK(names.View() == defaults.View());
    CHECK(source.FindKey("InspectorProbeComponent/Behavior/speed") != 0);
}

TEST(InspectorLayout_DerivedAppliesAfterParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle child = fixture.MakeProbe<InspectorProbeChildComponent>();
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!child.IsNull());
    REQUIRE(!probe.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(
        layouts
            .Register(GeneratedType<InspectorProbeChildComponent>::Id(), LayoutOwner, &LayoutChild)
            .IsOk());
    REQUIRE(layouts
                .Register(GeneratedType<InspectorProbeComponent>::Id(), LayoutOwner,
                          &LayoutRenderingFirst)
                .IsOk());

    // 파생 대상: 배치 없이는 Child 범주가 있다.
    InspectorSource source(fixture.allocator);
    const ObjectHandle children[] = {child};
    REQUIRE(source.SetTargets(fixture.Targets(children)).IsOk());
    CHECK(RootNamed(source, "Child") != 0);

    // 부모 배치(Rendering Important) 뒤에 파생 배치(Child 숨김·Rendering Uncommon)가 불린다.
    source.SetClassLayouts(&layouts);
    REQUIRE(source.SetTargets(fixture.Targets(children)).IsOk());
    CHECK(RootNamed(source, "Child") == 0);
    REQUIRE(source.RootCount() > 0u);
    CHECK(
        Describe(source, source.RootKey(source.RootCount() - 1)).displayName.text.SourcePattern() ==
        StringView("Rendering"));

    // 부모 대상에는 파생 배치가 불리지 않는다(Rendering 맨 앞).
    const ObjectHandle parents[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(parents)).IsOk());
    CHECK(Describe(source, source.RootKey(0)).displayName.text.SourcePattern() ==
          StringView("Rendering"));

    // 섞인 대상의 기준 타입은 공통 조상이라 부모 배치만 불린다.
    const ObjectHandle mixed[] = {child, probe};
    REQUIRE(source.SetTargets(fixture.Targets(mixed)).IsOk());
    CHECK(Describe(source, source.RootKey(0)).displayName.text.SourcePattern() ==
          StringView("Rendering"));
}

TEST(InspectorLayout_FailingLayoutIsDiscarded) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    const TypeId type = GeneratedType<InspectorProbeComponent>::Id();
    REQUIRE(layouts.Register(type, LayoutOwner, &LayoutFailing).IsOk());
    REQUIRE(layouts.Register(type, OtherOwner, &LayoutRenderingFirst).IsOk());

    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    String defaults(fixture.allocator);
    RootNames(source, defaults);

    // 실패한 배치의 Behavior 숨김은 버려지고(Warning) 다른 배치는 적용된다.
    source.SetClassLayouts(&layouts);
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(RootNamed(source, "Behavior") != 0);
    String names(fixture.allocator);
    String expected(fixture.allocator);
    RootNames(source, names);
    Moved(defaults.View(), "Rendering", "", expected);
    CHECK(names.View() == expected.View());
}

// 상태가 있는 배치는 delegate로 등록한다. 규칙은 함수와 같다.
TEST(InspectorLayout_DelegateLayouts) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorClassLayouts layouts(fixture.allocator);
    const TypeId type = GeneratedType<InspectorProbeComponent>::Id();
    usize calls = 0;
    const auto make = [&calls]() noexcept {
        return InspectorClassLayoutCall::CreateLambda(
            [&calls](InspectorLayoutBuilder& layout) noexcept {
                ++calls;
                return layout.HideCategory("Behavior");
            });
    };
    CHECK(layouts.Register(type, LayoutOwner, InspectorClassLayoutCall{}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(layouts.Register(type, LayoutOwner, make()).IsOk());
    CHECK(layouts.Register(type, LayoutOwner, make()).Error() == ErrorCode::AlreadyRegistered);
    CHECK(layouts.Register(type, LayoutOwner, &LayoutProbe).Error() ==
          ErrorCode::AlreadyRegistered);

    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(calls == 1u && RootNamed(source, "Behavior") == 0);
    CHECK(layouts.UnregisterOwner(LayoutOwner) == 1u);
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(calls == 1u && RootNamed(source, "Behavior") != 0);
}

TEST(InspectorLayout_RegistryAndBuilderRules) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    const TypeId type = GeneratedType<InspectorProbeComponent>::Id();
    CHECK(layouts.Register(TypeId{}, LayoutOwner, &LayoutLimits).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(layouts.Register(type, "", &LayoutLimits).Error() == ErrorCode::InvalidArgument);
    CHECK(layouts.Register(type, LayoutOwner, nullptr).Error() == ErrorCode::InvalidArgument);
    REQUIRE(layouts.Register(type, LayoutOwner, &LayoutLimits).IsOk());
    CHECK(layouts.Register(type, LayoutOwner, &LayoutProbe).Error() ==
          ErrorCode::AlreadyRegistered);
    // 같은 타입이라도 owner가 다르면 받는다.
    CHECK(layouts.Register(type, OtherOwner, &LayoutRenderingFirst).IsOk());
    CHECK(layouts.Size() == 2u);

    // 작성기: 빈 이름 InvalidArgument, 기록 상한을 넘으면 CapacityExceeded(앞 기록은 남아 짓기는
    // 성공한다).
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(layoutEmptyName == ErrorCode::InvalidArgument);
    CHECK(layoutOverflow == ErrorCode::CapacityExceeded);
    CHECK(source.RootCount() > 0u);

    CHECK(layouts.UnregisterOwner("NoSuchOwner") == 0u);
    CHECK(layouts.UnregisterOwner(LayoutOwner) == 1u);
    CHECK(layouts.UnregisterOwner(OtherOwner) == 1u);
    CHECK(layouts.Size() == 0u);
}

} // namespace inspector_layout_tests_file

#endif
