#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/Analyzers/SoundAnalyzers.h"
#include "../Private/Analyzers/SoundMeterView.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Accessibility/AccessibleValue.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 레벨 미터의 접근성 값 시험이다(Docs/Design/AudioSystem 3.65.5절): 채널 이름, 무음, 넘친 채널,
// 그린 값과 같음, 작은 변화는 같은 글자.
namespace sound_meter_view_tests_file {

using namespace rocks;

constexpr uint32 Rate = 48000;
constexpr uint32 Block = 512;
constexpr uint32 MaxChannels = 8;
constexpr Vec2 Area{300.0f, 200.0f};
// 값이 다 자리 잡는 블록 수다(1초).
constexpr uint32 SettleBlocks = Rate / Block;

struct MeterScene {
    MeterScene() noexcept : app(allocator) {
        auto shared = SharedPtr<editor::SoundAnalyzers>::TryMake(allocator, allocator);
        auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        REQUIRE(shared && shaper && root);
        analyzers = shared.Value();
        auto made = SharedPtr<editor::SoundMeterView>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()),
            SharedPtr<const editor::SoundAnalyzers>(analyzers));
        REQUIRE(made && made.Value()->Initialize() && root.Value()->TryAddChild(made.Value()));
        view = made.Value();
        app.SetRoot(root.Value());
    }

    // 채널마다 일정한 크기의 사각파를 낸다. RMS가 곧 그 크기다.
    void Feed(const float (&levels)[MaxChannels], uint32 blocks = SettleBlocks) noexcept {
        float samples[MaxChannels][Block];
        float* channels[MaxChannels];
        for (uint32 channel = 0; channel < MaxChannels; ++channel) {
            channels[channel] = samples[channel];
        }

        for (uint32 block = 0; block < blocks; ++block) {
            for (uint32 channel = 0; channel < MaxChannels; ++channel) {
                for (uint32 frame = 0; frame < Block; ++frame) {
                    samples[channel][frame] =
                        (frame & 32u) != 0 ? levels[channel] : -levels[channel];
                }
            }

            analyzers->Process(channels, Block);
        }
    }

    bool Paint() noexcept {
        view->Refresh();
        return app.UpdatePaintCache(ui::Geometry::Root(Area, {}), 1).IsOk();
    }

    bool Reads(StringView text) const noexcept {
        ui::AccessibleValue value(allocator);
        return view->GetAccessibleValue(value) && value.kind == ui::AccessibleValueKind::Text &&
               value.readOnly && value.text.View() == text;
    }

    bool HasNoValue() const noexcept {
        ui::AccessibleValue value(allocator);
        return view->GetAccessibleValue(value) && value.kind == ui::AccessibleValueKind::None;
    }

    mutable SystemAllocator allocator;
    SharedPtr<editor::SoundAnalyzers> analyzers;
    SharedPtr<editor::SoundMeterView> view;
    ui::Application app;
};

TEST(EditorAudio_SoundMeterReadsChannels) {
    MeterScene scene;
    CHECK(scene.HasNoValue());
    REQUIRE(scene.Paint());
    CHECK(scene.HasNoValue());

    struct Expected {
        uint32 channels;
        StringView text;
    };

    // 0.5는 -6 dB, 0.25는 -12 dB다.
    const float levels[MaxChannels] = {0.5f, 0.25f, 0.0f, 0.5f, 0.0f, 0.25f, 0.5f, 0.0f};
    const Expected rows[] = {
        {1, "-6 dB"},
        {2, "L -6 dB, R -12 dB"},
        {4, "L -6 dB, R -12 dB, Ls Silent, Rs -6 dB"},
        {6, "L -6 dB, R -12 dB, C Silent, LFE -6 dB, Ls Silent, Rs -12 dB"},
        {8, "L -6 dB, R -12 dB, C Silent, LFE -6 dB, Ls Silent, Rs -12 dB, Lb -6 dB, Rb Silent"}};
    for (const Expected& row : rows) {
        REQUIRE(scene.analyzers->Reset(row.channels, Rate));
        scene.Feed(levels);
        REQUIRE(scene.Paint());
        CHECK(scene.Reads(row.text));
    }

    scene.analyzers->Clear();
    REQUIRE(scene.Paint());
    CHECK(scene.HasNoValue());
}

TEST(EditorAudio_SoundMeterReadsWhatIsDrawn) {
    MeterScene scene;
    REQUIRE(scene.analyzers->Reset(2, Rate));
    scene.Feed({0.5f, 0.25f});
    REQUIRE(scene.Paint());
    REQUIRE(scene.Reads("L -6 dB, R -12 dB"));

    // 그리기 전에는 앞 값이고, 1 dB보다 작은 변화는 같은 글자다.
    scene.Feed({0.25f, 0.25f});
    CHECK(scene.Reads("L -6 dB, R -12 dB"));
    REQUIRE(scene.Paint());
    CHECK(scene.Reads("L -12 dB, R -12 dB"));
    scene.Feed({0.253f, 0.248f});
    REQUIRE(scene.Paint());
    CHECK(scene.Reads("L -12 dB, R -12 dB"));

    // 무음은 반올림하기 전의 값으로 정한다. 바닥(-60 dB)은 0.001이다.
    scene.Feed({0.00104f, 0.0009f}, SettleBlocks * 5);
    REQUIRE(scene.Paint());
    CHECK(scene.Reads("L -60 dB, R Silent"));

    // 넘친 줄이 보이는 동안만 넘쳤다고 읽는다.
    scene.Feed({1.5f, 0.25f}, 4);
    scene.Feed({0.25f, 0.25f});
    REQUIRE(scene.Paint());
    CHECK(scene.Reads("L -12 dB (clipped), R -12 dB"));
    // -12 dB에서 바닥까지 약 1.7초다. 넘친 줄은 4초 머문다.
    scene.Feed({0.0f, 0.0f}, SettleBlocks * 2);
    REQUIRE(scene.Paint());
    CHECK(scene.Reads("L Silent (clipped), R Silent"));
    scene.Feed({0.0f, 0.0f}, SettleBlocks * 5);
    REQUIRE(scene.Paint());
    CHECK(scene.Reads("L Silent, R Silent"));
}

} // namespace sound_meter_view_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
