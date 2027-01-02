#include "HapticComponentTestWorld.h"

#include <Base/Compiler.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Primitives/RenderVisualizerScene.h>
#include <World/Primitives/ShapeLineList.h>

// 에디터 뷰포트에서 진동 컴포넌트를 보여 주는 시험이다(Docs/Design/InputActions 10.7절).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace haptic_component_editor_tests_file {

using haptic_test::AttenuationNumber;
using haptic_test::BadAttenuationNumber;
using haptic_test::EffectNumber;
using haptic_test::HapticWorld;

namespace {

constexpr usize BoxLines = 12;
// 반경 1100의 원은 변이 더 많으므로 수 대신 닿는 거리를 본다.
constexpr double AssetReach = 1100.0;

// 다시 그리라는 알림만 세는 가짜 장면이다.
class RedrawCountScene final : public RenderVisualizerScene {
public:
    Result<SlotHandle> AddVisualizer(ObjectHandle, RenderVisualizerKind) noexcept override {
        return Result<SlotHandle>::Success(SlotHandle{++added, 1});
    }

    void RemoveVisualizer(SlotHandle) noexcept override {
    }

    void NotifyVisualizersChanged() noexcept override {
        ++notices;
    }

    uint32 added = 0;
    uint32 notices = 0;
};

struct ShownArea {
    usize lines = 0;
    // 원점에서 x 쪽으로 가장 멀리 간 거리다.
    double reach = 0.0;
};

ShownArea ReadShownArea(HapticWorld& test, ObjectHandle component) noexcept {
    ShownArea shown;
    test.Change(component, [&](const HapticComponent& haptic) noexcept {
        ShapeLineList lines(test.allocator);
        haptic.AppendEditorSelectionLines(lines);
        shown.lines = lines.Lines().Size();
        for (const ShapeLine& line : lines.Lines()) {
            shown.reach = line.start.x > shown.reach ? line.start.x : shown.reach;
        }
    });
    return shown;
}

} // namespace

TEST(HapticComponent_EditorIcon) {
    HapticWorld test(WorldKind::Editor);
    REQUIRE(test.ready);
    const ObjectHandle component = test.Add();
    test.Change(component, [](HapticComponent& haptic) noexcept {
        CHECK(haptic.DisplayedEditorSprite() == editor_sprites::HapticComponent);
        CHECK(!(haptic.EditorSpriteTint() == Color::White()));
        haptic.autoActivate = true;
        CHECK(haptic.EditorSpriteTint() == Color::White());
    });
}

// 선은 재생이 쓰는 감쇠의 것이다: 덮어쓴 값, 아니면 에셋의 값. 편집 World는 감쇠만 읽는다.
TEST(HapticComponent_EditorSelectionLines) {
    HapticWorld test(WorldKind::Editor);
    REQUIRE(test.ready);
    RedrawCountScene redraw;
    REQUIRE(test.world->SetRenderVisualizerScene(&redraw));
    const ObjectHandle component = test.Add();
    REQUIRE(!component.IsNull());
    CHECK(ReadShownArea(test, component).lines == 0);

    REQUIRE(test.AssignEffect(component, EffectNumber));
    test.Change(component,
                [](HapticComponent& haptic) noexcept { CHECK(!haptic.IsAssetLoadPending()); });
    REQUIRE(test.AssignAttenuation(component, AttenuationNumber));
    CHECK(ReadShownArea(test, component).lines == 0);
    const uint32 before = redraw.notices;
    REQUIRE(test.Settle());
    CHECK(redraw.notices > before);
    CHECK(math::Abs(ReadShownArea(test, component).reach - AssetReach) <= 1.0e-3);

    // 컴포넌트의 scale은 감쇠에 쓰지 않는다.
    test.Change(component, [](HapticComponent& haptic) noexcept {
        CHECK(haptic.SetRelativeScale(Vec3d(3.0, 3.0, 3.0)));
    });
    CHECK(math::Abs(ReadShownArea(test, component).reach - AssetReach) <= 1.0e-3);

    test.Change(component, [](HapticComponent& haptic) noexcept {
        haptic.overrideAttenuation = true;
        haptic.attenuationOverrides.shape = AttenuationShape::Box;
        haptic.attenuationOverrides.shapeExtents = Vec3(10.0f, 10.0f, 10.0f);
        haptic.attenuationOverrides.falloffDistance = 0.0f;
    });
    CHECK(ReadShownArea(test, component).lines == BoxLines);
    // 재생할 수 없는 값에는 범위가 없다.
    test.Change(component, [](HapticComponent& haptic) noexcept {
        haptic.attenuationOverrides.falloffDistance = -1.0f;
    });
    CHECK(ReadShownArea(test, component).lines == 0);

    // 읽을 수 없는 에셋과 빈 참조는 앞 에셋의 선을 남기지 않는다.
    test.Change(component,
                [](HapticComponent& haptic) noexcept { haptic.overrideAttenuation = false; });
    REQUIRE(test.AssignAttenuation(component, BadAttenuationNumber) && test.Settle());
    CHECK(ReadShownArea(test, component).lines == 0);
    REQUIRE(test.AssignAttenuation(component, AttenuationNumber) && test.Settle());
    CHECK(ReadShownArea(test, component).lines != 0);
    REQUIRE(test.AssignAttenuation(component, 0));
    CHECK(ReadShownArea(test, component).lines == 0);
    CHECK(test.world->SetRenderVisualizerScene(nullptr));
}

} // namespace haptic_component_editor_tests_file

#endif
