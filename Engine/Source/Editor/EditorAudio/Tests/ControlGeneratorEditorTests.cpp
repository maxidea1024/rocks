#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/ControlGeneratorCurve.h"
#include "../Private/ControlGeneratorEditorRegistration.h"
#include "EditorControlMixesTestSupport.h"

#include <AudioAssets/Modulation/ControlAdEnvelope.generated.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.h>
#include <TestSupport/Test.h>
#include <ToolElements/Charts/XYChart.h>

// 생성기 편집기 시험이다(Docs/Design/AudioSystem 3.60c.5절): 창에 곡선과 속성이 있고, 고친 값과
// 되돌린 값이 다음 프레임에 보이며, 잘못된 설정이면 까닭을 보인다.
namespace control_generator_editor_tests_file {

using namespace rocks;
using namespace rocks::control_mix_test;

constexpr uint64 AdId = 3650;
constexpr float DragPixels = 60.0f;

struct GeneratorScene : MixScene {
    GeneratorScene(const char* projectTag, const char* engineTag) noexcept
        : MixScene(projectTag, engineTag), editors(allocator) {
        made = made && EditorScene::Register() && editors.Register(preview.extensions, {}).IsOk();
    }

    // id 에셋의 창을 열어 그린다.
    bool OpenEditor(uint64 id, TypeId type) noexcept {
        auto opened = MakeContent(FixedId(id), type);
        if (!opened) {
            return false;
        }

        content = Move(opened.Value());
        curve = content.element ? editors.PreviewOf(*content.element) : nullptr;
        return curve != nullptr && Show(content);
    }

    bool Step() noexcept {
        editors.Tick();
        return Paint();
    }

    // 보이는 곡선의 길이(초)다.
    double Seconds() const noexcept {
        const Span<const ui::ChartPoint> points = curve->Points();
        return points.IsEmpty() ? 0.0 : points[points.Size() - 1].x;
    }

    bool SetLfo(StringView field, void (*fill)(ControlLfo&) noexcept) noexcept {
        return Edit<ControlLfo>(LfoId, field,
                                [fill](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                       ControlLfo& lfo) noexcept {
                                    fill(lfo);
                                    return true;
                                });
    }

    editor::ControlGeneratorEditorRegistration editors;
    editor::AssetEditorContent content;
    const editor::ControlGeneratorPreview* curve = nullptr;
};

TEST(EditorAudio_ControlLfoEditorShowsCurve) {
    GeneratorScene scene("LfoEditor", "LfoEditorEngine");
    REQUIRE(scene.made);
    CHECK(scene.editors.Register(scene.preview.extensions, {}).Error() == ErrorCode::AlreadyExists);
    const TypeId type = ObjectTypeIdOf<ControlLfo>();
    REQUIRE(scene.OpenEditor(LfoId, type));
    CHECK(scene.detailsMade == 1);
    ui::XYChart& chart = *scene.curve->Chart();

    // 저장된 LFO는 bypass다. 1에 흐린 선을 긋는다.
    CHECK(scene.curve->Points().Size() == 2 && scene.Seconds() == 2.0);
    const float faint = chart.Series(0)->color.a;
    CHECK(scene.preview.extensions.RunAssetEditorSelfCheck(type, *scene.content.element, {}));
    CHECK(chart.XAxis().Start() == 0.0 && chart.YAxis().Start() < 0.0 && chart.YAxis().End() > 1.0);

    REQUIRE(scene.SetLfoBypass(false) && scene.Step());
    CHECK(scene.curve->Points().Size() == 2 * editor::ControlCurvePartPoints + 1);
    CHECK(chart.Series(0)->color.a > faint);

    // 길이가 그대로면 확대한 보기를 지킨다. 길이가 달라지면 전체를 보인다.
    REQUIRE(chart.XAxis().SetView(0.5, chart.XAxis().Scale() * 2.0));
    REQUIRE(scene.SetLfo("shape", [](ControlLfo& lfo) noexcept { lfo.shape = LfoShape::Sine; }) &&
            scene.Step());
    CHECK(scene.curve->Points()[0].y == 0.5);
    CHECK(chart.XAxis().Start() == 0.5);

    // 세로 범위가 그대로면 끌어 옮긴 세로 보기도 지킨다.
    const Vec2 center = chart.GetGeometry().render.Apply(chart.GetGeometry().size * 0.5f);
    CHECK(chart.OnPointerEvent({.type = ui::PointerEventType::Down, .position = center}).handled);
    CHECK(chart
              .OnPointerEvent(
                  {.type = ui::PointerEventType::Move, .position = center + Vec2{0.0f, DragPixels}})
              .handled);
    CHECK(chart
              .OnPointerEvent(
                  {.type = ui::PointerEventType::Up, .position = center + Vec2{0.0f, DragPixels}})
              .handled);
    REQUIRE(scene.Paint());
    const double moved = chart.YAxis().Start();
    CHECK(moved > 0.0);
    REQUIRE(scene.SetLfo("phase", [](ControlLfo& lfo) noexcept { lfo.phase = 0.5f; }) &&
            scene.Step());
    CHECK(chart.YAxis().Start() == moved);
    REQUIRE(scene.SetLfo("frequency", [](ControlLfo& lfo) noexcept { lfo.frequency = 4.0f; }) &&
            scene.Step());
    CHECK(scene.Seconds() == 0.5 && chart.XAxis().Start() == 0.0);
    REQUIRE(scene.Undo(LfoId) && scene.Step());
    CHECK(scene.Seconds() == 2.0);

    // 1을 넘는 값은 세로 범위를 넓힌다.
    REQUIRE(scene.SetLfo("offset", [](ControlLfo& lfo) noexcept { lfo.offset = 1.0f; }) &&
            scene.Step());
    CHECK(chart.YAxis().End() > 2.0);

    // 놓은 창은 더 따르지 않는다.
    const double before = scene.Seconds();
    scene.content.release.Execute();
    CHECK(scene.detailsReleased == 1);
    CHECK(scene.editors.PreviewOf(*scene.content.element) == nullptr);
    CHECK(!scene.preview.extensions.RunAssetEditorSelfCheck(type, *scene.content.element, {}));
    REQUIRE(scene.SetLfo("frequency", [](ControlLfo& lfo) noexcept { lfo.frequency = 8.0f; }) &&
            scene.Step());
    CHECK(scene.Seconds() == before);
}

TEST(EditorAudio_ControlAdEnvelopeEditorExplainsNoOutput) {
    GeneratorScene scene("AdEditor", "AdEditorEngine");
    REQUIRE(scene.made);
    REQUIRE(scene.preview.sounds.Make<ControlAdEnvelope>(
        "/Game/Sounds/Ad", AdId, [](ObjectRegistry&, ObjectHandle, ControlAdEnvelope& ad) noexcept {
            ad.attackTime = 0.25f;
            ad.decayTime = 0.75f;
            return true;
        }));
    const TypeId type = ObjectTypeIdOf<ControlAdEnvelope>();
    CHECK(scene.preview.extensions.AssetEditorName(type) == editor::ControlAdEnvelopeEditorName);
    REQUIRE(scene.OpenEditor(AdId, type));
    const ui::XYChart& chart = *scene.curve->Chart();
    CHECK(scene.Seconds() == 2.0 && chart.NoDataLabel() == nullptr);

    const auto setTimes = [&](float attack, float decay) noexcept {
        const auto set = [&](StringView field, float ControlAdEnvelope::* member,
                             float value) noexcept {
            return scene.Edit<ControlAdEnvelope>(
                AdId, field,
                [member, value](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                ControlAdEnvelope& ad) noexcept {
                    ad.*member = value;
                    return true;
                });
        };
        return set("attackTime", &ControlAdEnvelope::attackTime, attack) &&
               set("decayTime", &ControlAdEnvelope::decayTime, decay) && scene.Step();
    };
    REQUIRE(setTimes(0.0f, 0.0f));
    CHECK(scene.curve->Points().IsEmpty());
    REQUIRE(chart.NoDataLabel() != nullptr);
    CHECK(chart.NoDataLabel()->GetText() ==
          "No output: a looping envelope needs an attack or decay time above 0");
    REQUIRE(setTimes(-1.0f, 0.5f));
    REQUIRE(chart.NoDataLabel() != nullptr);
    CHECK(chart.NoDataLabel()->GetText() == "No output: a setting is out of range");
    REQUIRE(setTimes(0.5f, 0.5f));
    CHECK(chart.NoDataLabel() == nullptr && scene.Seconds() == 2.0);

    scene.editors.Release();
    CHECK(scene.preview.extensions.AssetEditorName(type).IsEmpty());
    REQUIRE(scene.editors.Register(scene.preview.extensions, {}));
}

} // namespace control_generator_editor_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
