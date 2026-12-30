#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/ControlPatchCurve.h"
#include "ControlPatchEditorTestSupport.h"

#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <TestSupport/Test.h>
#include <ToolElements/Curves/CurveView.h>

// Patch 편집기 시험이다(Docs/Design/AudioSystem 3.65.4절): 입력마다 곡선이 있고, 고친 값과 되돌린
// 값이 다음 프레임에 보이며, 제목과 판독이 매개변수를 따르고, 잘못된 입력은 까닭을 보인다.
namespace control_patch_editor_tests_file {

using namespace rocks;
using namespace rocks::control_mix_test;

constexpr usize DefaultSeries = 0;
constexpr usize ValueSeries = 1;

TEST(EditorAudio_ControlPatchEditorShowsInputs) {
    PatchScene scene("PatchEditor", "PatchEditorEngine");
    REQUIRE(scene.made);
    CHECK(scene.editor.Register(scene.preview.extensions, {}).Error() == ErrorCode::AlreadyExists);
    const TypeId type = ObjectTypeIdOf<ControlPatch>();
    CHECK(scene.preview.extensions.AssetEditorName(type) == editor::ControlPatchEditorName);
    REQUIRE(scene.OpenEditor());
    CHECK(scene.detailsMade == 1);
    CHECK(scene.curves->Count() == 0 && scene.curves->ShowsEmptyText());
    CHECK(scene.preview.extensions.RunAssetEditorSelfCheck(type, *scene.content.element, {}));

    // 새 patch는 bypass라 흐리다.
    REQUIRE(scene.AddInput(ControlCurveType::Exp) && scene.AddInput(ControlCurveType::Linear));
    REQUIRE(scene.curves->Count() == 2);
    CHECK(!scene.curves->ShowsEmptyText());
    ui::XYChart& first = scene.Chart(0);
    CHECK(scene.curves->At(0).Points().Size() == editor::ControlPatchCurveParts + 1);
    CHECK(first.ReducedPointCount(ValueSeries) > 0 && first.ReducedPointCount(DefaultSeries) > 0);
    CHECK(first.Series(DefaultSeries)->dashLength > 0.0f);
    CHECK(scene.preview.extensions.RunAssetEditorSelfCheck(type, *scene.content.element, {}));
    const float faint = first.Series(ValueSeries)->color.a;
    const float faintLine = first.Series(DefaultSeries)->color.a;
    REQUIRE(scene.Edit<ControlPatch>(ControlPatchId, "bypass",
                                     [](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                        ControlPatch& patch) noexcept {
                                         patch.bypass = false;
                                         return true;
                                     }) &&
            scene.Step());
    CHECK(first.Series(ValueSeries)->color.a > faint);
    CHECK(first.Series(DefaultSeries)->color.a > faintLine);

    // 되돌리면 입력도 되돌아온다.
    REQUIRE(scene.Undo(ControlPatchId) && scene.Undo(ControlPatchId) && scene.Step());
    REQUIRE(scene.curves->Count() == 1);
    REQUIRE(scene.Undo(ControlPatchId) && scene.Step());
    CHECK(scene.curves->Count() == 0 && scene.curves->ShowsEmptyText());

    // 놓은 창은 더 따르지 않는다.
    scene.content.release.Execute();
    CHECK(scene.detailsReleased == 1);
    CHECK(scene.editor.CurvesOf(*scene.content.element) == nullptr);
    CHECK(!scene.preview.extensions.RunAssetEditorSelfCheck(type, *scene.content.element, {}));
    scene.editor.Release();
    CHECK(scene.preview.extensions.AssetEditorName(type).IsEmpty());
    REQUIRE(scene.editor.Register(scene.preview.extensions, {}));
}

TEST(EditorAudio_ControlPatchEditorFollowsParameters) {
    PatchScene scene("PatchParameters", "PatchParametersEngine");
    REQUIRE(scene.made && scene.OpenEditor() && scene.AddInput(ControlCurveType::Linear));
    CHECK(scene.Reads(0, "Bus (Unset): Normalized to Normalized"));
    CHECK(scene.curves->At(0).DefaultValue() == 1.0);
    scene.Chart(0).SetReadoutX(0.5);
    REQUIRE(scene.Paint());
    CHECK(scene.Reads(0, "x = 0.500\nDefault: 1.00\nValue: 0.500"));

    REQUIRE(scene.Packages().Open(FixedId(BusId)) &&
            scene.Packages().Open(FixedId(FilterParameterId)) &&
            scene.Packages().Open(FixedId(VolumeParameterId)));
    REQUIRE(scene.SetBus(0, RepresentativeOf(scene.Packages(), BusId)));
    CHECK(scene.Reads(0, "Bus: Normalized to Normalized"));
    REQUIRE(scene.SetOutput(RepresentativeOf(scene.Packages(), VolumeParameterId)));
    CHECK(scene.Reads(0, "Bus: Normalized to Volume (dB)"));
    CHECK(scene.curves->At(0).DefaultValue() == 0.75);
    CHECK(scene.Reads(0, "dB (0.750)") && scene.Reads(0, "dB (0.500)"));

    // 버스의 매개변수는 가로다.
    REQUIRE(scene.Edit<ControlBus>(BusId, "parameter",
                                   [&](ObjectRegistry& objects, const ObjectAccessContext& access,
                                       ObjectHandle handle, ControlBus& bus) noexcept {
                                       return objects
                                           .SetReference(access, handle, bus.parameter,
                                                         RepresentativeOf(scene.Packages(),
                                                                          FilterParameterId))
                                           .IsOk();
                                   }) &&
            scene.Step());
    CHECK(scene.Reads(0, "Bus: Filter (Hz) to Volume (dB)"));
    CHECK(scene.Reads(0, "x = 632 Hz (0.500)"));
}

TEST(EditorAudio_ControlPatchEditorRangeAndProblems) {
    PatchScene scene("PatchRange", "PatchRangeEngine");
    REQUIRE(scene.made && scene.OpenEditor() && scene.AddInput(ControlCurveType::Custom) &&
            scene.AddInput(ControlCurveType::Exp));
    REQUIRE(scene.Packages().Open(FixedId(VolumeParameterId)));
    REQUIRE(scene.SetOutput(RepresentativeOf(scene.Packages(), VolumeParameterId)));
    REQUIRE(scene.EditInputs([](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                ControlPatch& patch) noexcept {
        const TangentCurveKey keys[] = {
            {.time = 0.0f, .value = -1.0f, .interp = CurveInterp::Linear},
            {.time = 1.0f, .value = 3.0f, .interp = CurveInterp::Linear}};
        return patch.inputs[0].custom.curve.TrySetKeys(keys).IsOk();
    }));

    // 자르는 출력은 0에서 1만 보이고, 자르지 않으면 모든 키가 들어온다. 고치는 곡선도 같다.
    REQUIRE(scene.curves->EditorAt(0) != nullptr && scene.curves->EditorAt(1) == nullptr);
    const ui::CurveView& view = *scene.curves->EditorAt(0)->View();
    Interval<double> vertical = view.Space().Value();
    CHECK(vertical.min < 0.0 && vertical.min > -0.5 && vertical.max > 1.0 && vertical.max < 1.5);
    CHECK(view.ValueGuide() == Optional<double>(0.75));
    REQUIRE(scene.Edit<ControlVolumeParameter>(VolumeParameterId, "clampToNormalizedRange",
                                               [](ObjectRegistry&, const ObjectAccessContext&,
                                                  ObjectHandle,
                                                  ControlVolumeParameter& volume) noexcept {
                                                   volume.clampToNormalizedRange = false;
                                                   return true;
                                               }) &&
            scene.Step());
    vertical = view.Space().Value();
    CHECK(vertical.min < -1.0 && vertical.max > 3.0);

    // 잘못된 입력만 까닭을 보이고 다른 입력은 그대로다.
    const auto setScalar = [&](float scalar) noexcept {
        return scene.EditInputs([scalar](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                         ControlPatch& patch) noexcept {
            patch.inputs[1].scalar = scalar;
            return true;
        });
    };
    REQUIRE(setScalar(0.0f));
    CHECK(scene.curves->At(1).Points().IsEmpty());
    REQUIRE(scene.Chart(1).NoDataLabel() != nullptr);
    CHECK(scene.Chart(1).NoDataLabel()->GetText() ==
          "No curve: the exponential scalar is out of range");
    CHECK(scene.curves->IsDrawn(0) && !scene.curves->IsDrawn(1));
    CHECK(!scene.preview.extensions.RunAssetEditorSelfCheck(ObjectTypeIdOf<ControlPatch>(),
                                                            *scene.content.element, {}));
    REQUIRE(setScalar(4.0f));
    CHECK(!scene.curves->At(1).Points().IsEmpty() && scene.Chart(1).NoDataLabel() == nullptr);
}

// 셸 self-test와 같은 검사다: 입력 셋을 더하고, 고치는 곡선의 키를 골라 캡처한다.
TEST(EditorAudio_ControlPatchEditorSelfCheckCaptures) {
    PatchScene scene("PatchSelfCheck", "PatchSelfCheckEngine");
    REQUIRE(scene.made && scene.OpenEditor());
    uint32 captures = 0;
    usize selected = 0;
    editor::PanelSelfCheckContext context;
    context.scratchProject = true;
    context.drawFrames = editor::PanelSelfCheckDrawFrames::CreateLambda(
        [&scene]() noexcept { return scene.Step(); });
    context.capture =
        editor::PanelSelfCheckCapture::CreateLambda([&](StringView fileName) noexcept {
            ++captures;
            const editor::ControlPatchCurveEditor* curve = scene.curves->EditorAt(0);
            selected = curve != nullptr ? curve->View()->Selection().Size() : 0;
            return fileName == "ControlPatchCurves.ppm";
        });
    CHECK(scene.preview.extensions.RunAssetEditorSelfCheck(ObjectTypeIdOf<ControlPatch>(),
                                                           *scene.content.element, context));
    CHECK(captures == 1 && selected == 1 && scene.curves->Count() == 3);
}

} // namespace control_patch_editor_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
