#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/ControlPatchCurve.h"
#include "../Private/ControlPatchEditorRegistration.h"
#include "EditorControlMixesTestSupport.h"

#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.generated.h>
#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <AudioAssets/Modulation/ControlPatch.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.generated.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.h>
#include <TestSupport/Test.h>
#include <ToolElements/Charts/XYChart.h>

// Patch 편집기 시험이다(Docs/Design/AudioSystem 3.65.4절): 입력마다 곡선이 있고, 고친 값과 되돌린
// 값이 다음 프레임에 보이며, 제목과 판독이 매개변수를 따르고, 잘못된 입력은 까닭을 보인다.
namespace control_patch_editor_tests_file {

using namespace rocks;
using namespace rocks::control_mix_test;

constexpr uint64 VolumeId = 3660;
constexpr uint64 FilterId = 3661;
constexpr uint64 PatchId = 3662;
constexpr usize DefaultSeries = 0;
constexpr usize ValueSeries = 1;

struct PatchScene : MixScene {
    PatchScene(const char* projectTag, const char* engineTag) noexcept
        : MixScene(projectTag, engineTag), editor(allocator) {
        made = made && EditorScene::Register() && editor.Register(preview.extensions, {}).IsOk() &&
               MakePatch();
    }

    bool MakePatch() noexcept {
        SoundScene& sounds = preview.sounds;
        return sounds.Make<ControlFilterFrequencyParameter>(
                   "/Game/Sounds/Filter", FilterId,
                   [](ObjectRegistry&, ObjectHandle, ControlFilterFrequencyParameter&) noexcept {
                       return true;
                   }) &&
               sounds.Make<ControlVolumeParameter>(
                   "/Game/Sounds/Volume", VolumeId,
                   [](ObjectRegistry&, ObjectHandle, ControlVolumeParameter& volume) noexcept {
                       volume.defaultNormalized = 0.75f;
                       return true;
                   }) &&
               sounds.Make<ControlPatch>(
                   "/Game/Sounds/Patch", PatchId,
                   [](ObjectRegistry&, ObjectHandle, ControlPatch&) noexcept { return true; });
    }

    bool OpenEditor() noexcept {
        auto opened = MakeContent(FixedId(PatchId), ObjectTypeIdOf<ControlPatch>());
        if (!opened) {
            return false;
        }

        content = Move(opened.Value());
        curves = content.element ? editor.CurvesOf(*content.element) : nullptr;
        return curves != nullptr && Show(content);
    }

    bool Step() noexcept {
        editor.Tick();
        return Paint();
    }

    template <class Fill>
    bool EditInputs(const Fill& fill) noexcept {
        return Edit<ControlPatch>(PatchId, "inputs", fill) && Step();
    }

    bool AddInput(ControlCurveType curve) noexcept {
        return EditInputs([curve](ObjectRegistry& objects, const ObjectAccessContext& access,
                                  ObjectHandle handle, ControlPatch& patch) noexcept {
            auto index = objects.AddElement(access, handle, patch.inputs);
            if (index) {
                patch.inputs[index.Value()].curve = curve;
            }

            return index.IsOk();
        });
    }

    bool SetBus(usize at, ObjectHandle bus) noexcept {
        return EditInputs([at, bus](ObjectRegistry& objects, const ObjectAccessContext& access,
                                    ObjectHandle handle, ControlPatch& patch) noexcept {
            return objects
                .SetElementReference(access, handle, patch.inputs, at, patch.inputs[at].bus, bus)
                .IsOk();
        });
    }

    bool SetOutput(ObjectHandle parameter) noexcept {
        return Edit<ControlPatch>(
                   PatchId, "outputParameter",
                   [parameter](ObjectRegistry& objects, const ObjectAccessContext& access,
                               ObjectHandle handle, ControlPatch& patch) noexcept {
                       return objects.SetReference(access, handle, patch.outputParameter, parameter)
                           .IsOk();
                   }) &&
               Step();
    }

    ui::XYChart& Chart(usize at) const noexcept {
        return *curves->At(at).Chart();
    }

    // 화면 판독기가 읽는 차트의 요약이다. 제목과 판독이 들어 있다.
    bool Reads(usize at, StringView text) noexcept {
        String shown(preview.sounds.env.allocator);
        return Chart(at).GetAccessibleText(shown).IsOk() &&
               shown.View().Contains(text, StringComparison::CaseSensitive);
    }

    editor::ControlPatchEditorRegistration editor;
    editor::AssetEditorContent content;
    const editor::ControlPatchCurveList* curves = nullptr;
};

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
    REQUIRE(scene.Edit<ControlPatch>(PatchId, "bypass",
                                     [](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                        ControlPatch& patch) noexcept {
                                         patch.bypass = false;
                                         return true;
                                     }) &&
            scene.Step());
    CHECK(first.Series(ValueSeries)->color.a > faint);
    CHECK(first.Series(DefaultSeries)->color.a > faintLine);

    // 되돌리면 입력도 되돌아온다.
    REQUIRE(scene.Undo(PatchId) && scene.Undo(PatchId) && scene.Step());
    REQUIRE(scene.curves->Count() == 1);
    REQUIRE(scene.Undo(PatchId) && scene.Step());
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

    REQUIRE(scene.Packages().Open(FixedId(BusId)) && scene.Packages().Open(FixedId(FilterId)) &&
            scene.Packages().Open(FixedId(VolumeId)));
    REQUIRE(scene.SetBus(0, RepresentativeOf(scene.Packages(), BusId)));
    CHECK(scene.Reads(0, "Bus: Normalized to Normalized"));
    REQUIRE(scene.SetOutput(RepresentativeOf(scene.Packages(), VolumeId)));
    CHECK(scene.Reads(0, "Bus: Normalized to Volume (dB)"));
    CHECK(scene.curves->At(0).DefaultValue() == 0.75);
    CHECK(scene.Reads(0, "dB (0.750)") && scene.Reads(0, "dB (0.500)"));

    // 버스의 매개변수는 가로다.
    REQUIRE(scene.Edit<ControlBus>(BusId, "parameter",
                                   [&](ObjectRegistry& objects, const ObjectAccessContext& access,
                                       ObjectHandle handle, ControlBus& bus) noexcept {
                                       return objects
                                           .SetReference(
                                               access, handle, bus.parameter,
                                               RepresentativeOf(scene.Packages(), FilterId))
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
    REQUIRE(scene.Packages().Open(FixedId(VolumeId)));
    REQUIRE(scene.SetOutput(RepresentativeOf(scene.Packages(), VolumeId)));
    REQUIRE(scene.EditInputs([](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                ControlPatch& patch) noexcept {
        const TangentCurveKey keys[] = {
            {.time = 0.0f, .value = -1.0f, .interp = CurveInterp::Linear},
            {.time = 1.0f, .value = 3.0f, .interp = CurveInterp::Linear}};
        return patch.inputs[0].custom.curve.TrySetKeys(keys).IsOk();
    }));

    // 자르는 출력은 0에서 1만 보이고, 자르지 않으면 모든 점이 들어온다.
    const ui::ChartAxis& vertical = scene.Chart(0).YAxis();
    CHECK(vertical.Start() < 0.0 && vertical.Start() > -0.5 && vertical.End() < 1.5);
    REQUIRE(scene.Edit<ControlVolumeParameter>(VolumeId, "clampToNormalizedRange",
                                               [](ObjectRegistry&, const ObjectAccessContext&,
                                                  ObjectHandle,
                                                  ControlVolumeParameter& volume) noexcept {
                                                   volume.clampToNormalizedRange = false;
                                                   return true;
                                               }) &&
            scene.Step());
    CHECK(vertical.Start() < -1.0 && vertical.End() > 3.0);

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
    CHECK(!scene.curves->At(0).Points().IsEmpty() && scene.Chart(0).NoDataLabel() == nullptr);
    CHECK(!scene.preview.extensions.RunAssetEditorSelfCheck(ObjectTypeIdOf<ControlPatch>(),
                                                            *scene.content.element, {}));
    REQUIRE(setScalar(4.0f));
    CHECK(!scene.curves->At(1).Points().IsEmpty() && scene.Chart(1).NoDataLabel() == nullptr);
}

} // namespace control_patch_editor_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
