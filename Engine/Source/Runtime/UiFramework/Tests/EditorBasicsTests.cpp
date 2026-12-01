#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/RolloutBox.h>
#include <UiFramework/Layout/SizeBox.h>

// 에디터 기본 부품 시험이다(Docs/Design/UiToolkit 31장 UW4c). c0 기반: RolloutBox 배율 애니메이션
// (주입 시계·루트 끝값·비유한 무시), 접근성 상태(체크·펼침), 버튼 글자·단순 글자 버튼 스타일 값.

namespace rocks::ui {

namespace {

constexpr Vec2 EditorBasicsViewport{100, 100};
constexpr float RolloutBodyHeight = 40;
constexpr double RolloutSeconds = 0.1;
constexpr double RolloutHalfStep = 0.05;
// CubicOut 절반 = 1 − 0.5³이다.
constexpr float CubicOutHalf = 0.875f;

} // namespace

// 배율 애니메이션은 Application 프레임 타이머·주입 시계로 진행하고 끝나면 타이머를 놓는다. 트리
// 밖이면 끝값으로 바로 간다.
TEST(UiFramework_RolloutBoxAnimatesWithInjectedClock) {
    SystemAllocator allocator;
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto rollout = SharedPtr<RolloutBox>::TryMake(allocator, allocator);
    auto body = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    REQUIRE(host && rollout && body);
    REQUIRE(body.Value()->SetHeightOverride(RolloutBodyHeight));
    REQUIRE(body.Value()->SetWidthOverride(RolloutBodyHeight));
    REQUIRE(rollout.Value()->TryAddChild(body.Value()));
    CHECK(rollout.Value()->TryAddChild(body.Value()).Error() == ErrorCode::AlreadyExists);
    REQUIRE(host.Value()->TryAddChild(rollout.Value()));
    app.SetRoot(host.Value());
    const Geometry viewport = Geometry::Root(EditorBasicsViewport, {});
    rollout.Value()->SetScale(0);
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(rollout.Value()->ComputeDesiredSize(1).y == 0);
    rollout.Value()->AnimateTo(1, RolloutSeconds, RolloutEasing::CubicOut);
    REQUIRE(rollout.Value()->IsAnimating());
    // 타이머는 배치(PrepareLayout)에서 프레임마다 한 번 진행한다.
    const auto frame = [&]() noexcept {
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    REQUIRE(frame());
    clock.Advance(RolloutHalfStep);
    REQUIRE(frame());
    CHECK(math::Abs(rollout.Value()->Scale() - CubicOutHalf) < 1e-4f);
    clock.Advance(RolloutHalfStep);
    REQUIRE(frame());
    CHECK(rollout.Value()->Scale() == 1 && !rollout.Value()->IsAnimating());
    REQUIRE(frame());
    CHECK(rollout.Value()->ComputeDesiredSize(1).y == RolloutBodyHeight);

    auto lone = SharedPtr<RolloutBox>::TryMake(allocator, allocator);
    REQUIRE(lone);
    lone.Value()->SetScale(0);
    lone.Value()->AnimateTo(1, RolloutSeconds, RolloutEasing::CubicIn);
    CHECK(lone.Value()->Scale() == 1 && !lone.Value()->IsAnimating());
    lone.Value()->SetScale(platform::PlatformMath::QuietNaN<float>());
    CHECK(lone.Value()->Scale() == 1);
    lone.Value()->SetScale(2);
    CHECK(lone.Value()->Scale() == 1);
}

// 접근성 상태: 체크 상자는 체크 상태, 콤보는 펼침 상태와 ComboBox 역할이다.
TEST(UiFramework_AccessibleStateReportsCheckAndExpansion) {
    SystemAllocator allocator;
    auto check = SharedPtr<CheckBox>::TryMake(allocator, allocator);
    auto combo = SharedPtr<ComboBox>::TryMake(allocator, allocator);
    REQUIRE(check && combo);
    REQUIRE(check.Value()->SetState(CheckState::Checked));
    CHECK(*check.Value()->GetAccessibleState().checked == AccessibleCheck::Checked);
    REQUIRE(check.Value()->SetState(CheckState::Indeterminate));
    CHECK(*check.Value()->GetAccessibleState().checked == AccessibleCheck::Mixed);
    CHECK(!check.Value()->GetAccessibleState().expanded.HasValue());
    CHECK(combo.Value()->GetAccessibleRole() == AccessibleRole::ComboBox);
    REQUIRE(combo.Value()->GetAccessibleState().expanded.HasValue());
    CHECK(!*combo.Value()->GetAccessibleState().expanded);
}

// 버튼 스타일 값(UE StarshipCoreStyle.cpp 1457–1458·1489–1491·1511행).
TEST(UiFramework_ActionButtonBaseStyles) {
    CHECK(SimpleLabelButtonStyle().normalPadding == Vec4(4, 1, 4, 1));
    CHECK(SimpleLabelButtonStyle().pressedPadding == Vec4(4, 2, 4, 0));
    CHECK(SimpleLabelButtonStyle().hovered == SimpleButtonStyle().hovered);
    CHECK(PrimaryIconButtonStyle().normalPadding == Vec4(4, 1.5f, 4, 1.5f));
    CHECK(PrimaryIconButtonStyle().normal == PrimaryButtonStyle().normal);
    CHECK(PrimaryButtonTextStyle().font.typeface == Typeface::Bold);
    CHECK(ButtonTextStyle() == NormalTextStyle());
}

} // namespace rocks::ui
