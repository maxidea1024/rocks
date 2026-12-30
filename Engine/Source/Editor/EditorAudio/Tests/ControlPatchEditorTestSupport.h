#pragma once

#include "../Private/ControlPatchEditorRegistration.h"
#include "EditorControlMixesTestSupport.h"

#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.generated.h>
#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <AudioAssets/Modulation/ControlPatch.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.generated.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.h>
#include <Base/Compiler.h>
#include <ToolElements/Charts/XYChart.h>

// Patch 편집기 시험이 함께 쓰는 장면이다(Docs/Design/AudioSystem 3.65.4·3.66절). 빈 patch 하나와
// 매개변수 둘이 저장돼 있다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::control_mix_test {

inline constexpr uint64 VolumeParameterId = 3660;
inline constexpr uint64 FilterParameterId = 3661;
inline constexpr uint64 ControlPatchId = 3662;

struct PatchScene : MixScene {
    PatchScene(const char* projectTag, const char* engineTag) noexcept
        : MixScene(projectTag, engineTag), editor(allocator) {
        made = made && EditorScene::Register() && editor.Register(preview.extensions, {}).IsOk() &&
               MakePatch();
    }

    bool MakePatch() noexcept {
        SoundScene& sounds = preview.sounds;
        return sounds.Make<ControlFilterFrequencyParameter>(
                   "/Game/Sounds/Filter", FilterParameterId,
                   [](ObjectRegistry&, ObjectHandle, ControlFilterFrequencyParameter&) noexcept {
                       return true;
                   }) &&
               sounds.Make<ControlVolumeParameter>(
                   "/Game/Sounds/Volume", VolumeParameterId,
                   [](ObjectRegistry&, ObjectHandle, ControlVolumeParameter& volume) noexcept {
                       volume.defaultNormalized = 0.75f;
                       return true;
                   }) &&
               sounds.Make<ControlPatch>(
                   "/Game/Sounds/Patch", ControlPatchId,
                   [](ObjectRegistry&, ObjectHandle, ControlPatch&) noexcept { return true; });
    }

    bool OpenEditor() noexcept {
        auto opened = MakeContent(FixedId(ControlPatchId), ObjectTypeIdOf<ControlPatch>());
        if (!opened) {
            return false;
        }

        content = Move(opened.Value());
        curves = content.element ? editor.CurvesOf(*content.element) : nullptr;
        return curves != nullptr && Show(content);
    }

    bool Step() noexcept {
        editor.Tick();
        // 셸 프레임처럼 화면의 타이머도 돈다.
        app.BeginFrame();
        return Paint();
    }

    template <class Fill>
    bool EditInputs(const Fill& fill) noexcept {
        return Edit<ControlPatch>(ControlPatchId, "inputs", fill) && Step();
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
                   ControlPatchId, "outputParameter",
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

} // namespace rocks::control_mix_test

#endif // ROCKS_WITH_EDITOR_DATA
