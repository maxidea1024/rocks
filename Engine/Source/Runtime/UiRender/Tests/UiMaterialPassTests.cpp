#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiRender/UiMaterialPass.h>
#include <stddef.h>

// UI 머티리얼 pass 그리기 값 시험이다(Docs/Design/UiToolkit 41.11절 b3b 13항): 블렌드 표(모드 ×
// 대상 종류), 루트 상수 배치·값, 텍스처 상태 hook. 장치 그리기는 b7 self-test다.
namespace rocks::ui {

namespace {

using graphics::BlendFactor;

struct BlendRow {
    BlendMode mode;
    UiMaterialTargetKind target;
    bool enable;
    BlendFactor sourceColor;
    BlendFactor destinationColor;
    BlendFactor sourceAlpha;
    BlendFactor destinationAlpha;
};

constexpr UiMaterialTargetKind Window = UiMaterialTargetKind::Window;
constexpr UiMaterialTargetKind Offscreen = UiMaterialTargetKind::Offscreen;

// 41.11절 10항 표다(블렌드 없음 행의 계수는 기본값).
constexpr BlendRow BlendTable[] = {
    {BlendMode::Opaque, Window, false, BlendFactor::One, BlendFactor::Zero, BlendFactor::One,
     BlendFactor::Zero},
    {BlendMode::Masked, Window, false, BlendFactor::One, BlendFactor::Zero, BlendFactor::One,
     BlendFactor::Zero},
    {BlendMode::Opaque, Offscreen, true, BlendFactor::SourceAlpha, BlendFactor::InverseSourceAlpha,
     BlendFactor::One, BlendFactor::InverseSourceAlpha},
    {BlendMode::Masked, Offscreen, true, BlendFactor::SourceAlpha, BlendFactor::InverseSourceAlpha,
     BlendFactor::One, BlendFactor::InverseSourceAlpha},
    {BlendMode::Translucent, Window, true, BlendFactor::SourceAlpha,
     BlendFactor::InverseSourceAlpha, BlendFactor::One, BlendFactor::InverseSourceAlpha},
    {BlendMode::Translucent, Offscreen, true, BlendFactor::SourceAlpha,
     BlendFactor::InverseSourceAlpha, BlendFactor::One, BlendFactor::InverseSourceAlpha},
    {BlendMode::Additive, Window, true, BlendFactor::One, BlendFactor::One, BlendFactor::One,
     BlendFactor::One},
    {BlendMode::Additive, Offscreen, true, BlendFactor::One, BlendFactor::One, BlendFactor::Zero,
     BlendFactor::One},
    {BlendMode::Modulate, Window, true, BlendFactor::Zero, BlendFactor::SourceColor,
     BlendFactor::One, BlendFactor::Zero},
    {BlendMode::Modulate, Offscreen, true, BlendFactor::Zero, BlendFactor::SourceColor,
     BlendFactor::One, BlendFactor::Zero},
    {BlendMode::AlphaComposite, Window, true, BlendFactor::One, BlendFactor::InverseSourceAlpha,
     BlendFactor::One, BlendFactor::InverseSourceAlpha},
    {BlendMode::AlphaComposite, Offscreen, true, BlendFactor::One, BlendFactor::InverseSourceAlpha,
     BlendFactor::One, BlendFactor::InverseSourceAlpha},
    {BlendMode::AlphaHoldout, Window, true, BlendFactor::Zero, BlendFactor::InverseSourceAlpha,
     BlendFactor::Zero, BlendFactor::InverseSourceAlpha},
    {BlendMode::AlphaHoldout, Offscreen, true, BlendFactor::Zero, BlendFactor::InverseSourceAlpha,
     BlendFactor::Zero, BlendFactor::InverseSourceAlpha},
    // 표에 없는 모드는 UE처럼 Opaque다.
    {BlendMode::TranslucentColoredTransmittance, Window, false, BlendFactor::One, BlendFactor::Zero,
     BlendFactor::One, BlendFactor::Zero},
};

} // namespace

TEST(UiRender_MaterialBlendTable) {
    for (const BlendRow& row : BlendTable) {
        const graphics::ColorTargetBlend blend = UiMaterialBlend(row.mode, row.target);
        CHECK(blend.enable == row.enable);
        CHECK(blend.sourceColor == row.sourceColor);
        CHECK(blend.destinationColor == row.destinationColor);
        CHECK(blend.sourceAlpha == row.sourceAlpha);
        CHECK(blend.destinationAlpha == row.destinationAlpha);
        CHECK(blend.colorOperation == graphics::BlendOperation::Add);
        CHECK(blend.alphaOperation == graphics::BlendOperation::Add);
        // Modulate만 알파를 쓰지 않는다(UE CW_RGB).
        const graphics::ColorWriteMask mask = row.mode == BlendMode::Modulate
                                                  ? graphics::ColorWriteMask::Red |
                                                        graphics::ColorWriteMask::Green |
                                                        graphics::ColorWriteMask::Blue
                                                  : graphics::ColorWriteMask::All;
        CHECK(blend.writeMask == mask);
    }
}

TEST(UiRender_MaterialConstantsLayout) {
    // UiMaterial.rsf UiMaterialConstants 순서(float4 여섯)다.
    CHECK(offsetof(UiMaterialConstants, screen) == 0);
    CHECK(offsetof(UiMaterialConstants, target) == 16);
    CHECK(offsetof(UiMaterialConstants, time) == 32);
    CHECK(offsetof(UiMaterialConstants, params) == 48);
    CHECK(offsetof(UiMaterialConstants, radii) == 64);
    CHECK(offsetof(UiMaterialConstants, outline) == 80);

    const Vec4 screen{0.25f, -0.5f, -1.0f, 1.0f};
    const UiMaterialTime time{3.0f, 4.0f, 0.5f};
    DrawCommand box;
    box.roundedBox = true;
    box.roundedSize = {40.0f, 20.0f};
    box.outlineWidth = 2.0f;
    box.cornerRadius = {1.0f, 2.0f, 3.0f, 4.0f};
    box.outlineColor = {0.1f, 0.2f, 0.3f, 0.4f};
    const UiMaterialConstants rounded = MakeUiMaterialConstants(screen, 8, 4, time, box);
    CHECK(rounded.screen.x == 0.25f && rounded.screen.y == -0.5f && rounded.screen.z == -1.0f &&
          rounded.screen.w == 1.0f);
    CHECK(rounded.target.x == 8.0f && rounded.target.y == 4.0f && rounded.target.z == 0.125f &&
          rounded.target.w == 0.25f);
    CHECK(rounded.time.x == 3.0f && rounded.time.y == 4.0f && rounded.time.z == 0.5f &&
          rounded.time.w == 0.0f);
    CHECK(rounded.params.x == 0.0f && rounded.params.y == 2.0f && rounded.params.z == 40.0f &&
          rounded.params.w == 20.0f);
    CHECK(rounded.radii.x == 1.0f && rounded.radii.w == 4.0f);
    CHECK(rounded.outline.r == 0.1f && rounded.outline.a == 0.4f);

    // 사각형 명령은 둥근 상자 값을 0으로 둔다(같은 명령의 다른 칸이 남지 않는다).
    box.roundedBox = false;
    const UiMaterialConstants plain = MakeUiMaterialConstants(screen, 8, 4, time, box);
    CHECK(plain.params.y == 0.0f && plain.params.z == 0.0f && plain.radii.x == 0.0f &&
          plain.outline.a == 0.0f);
    CHECK(plain.time.x == 3.0f);
}

TEST(UiRender_MaterialTextureStateHook) {
    SystemAllocator allocator;
    render::RenderHandleTable handles(allocator);
    auto pending = handles.Reserve(render::RenderResourceKind::Texture);
    auto failed = handles.Reserve(render::RenderResourceKind::Texture);
    auto retired = handles.Reserve(render::RenderResourceKind::Texture);
    auto removed = handles.Reserve(render::RenderResourceKind::Texture);
    REQUIRE(pending && failed && retired && removed);
    REQUIRE(handles.MarkFailed(failed.Value(), ErrorCode::OutOfMemory));
    REQUIRE(handles.BeginRetire(retired.Value()));
    REQUIRE(handles.BeginRetire(removed.Value()));
    REQUIRE(handles.Remove(removed.Value()));

    CHECK(UiMaterialTextureState(handles, pending.Value()) == render::RenderResourceState::Pending);
    CHECK(UiMaterialTextureState(handles, failed.Value()) == render::RenderResourceState::Failed);
    CHECK(UiMaterialTextureState(handles, retired.Value()) == render::RenderResourceState::Retired);
    // 표에 없는 handle(지운 handle·빈 handle)은 Failed다(41.11절 b3a 리뷰 7항).
    CHECK(UiMaterialTextureState(handles, removed.Value()) == render::RenderResourceState::Failed);
    CHECK(UiMaterialTextureState(handles, render::RenderHandle{}) ==
          render::RenderResourceState::Failed);

    REQUIRE(handles.BeginRetire(pending.Value()));
    REQUIRE(handles.Remove(pending.Value()));
    REQUIRE(handles.BeginRetire(failed.Value()));
    REQUIRE(handles.Remove(failed.Value()));
    REQUIRE(handles.Remove(retired.Value()));
}

} // namespace rocks::ui
