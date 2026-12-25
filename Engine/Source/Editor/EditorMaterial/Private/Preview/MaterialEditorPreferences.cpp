#include "MaterialEditorPreferences.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringBuilder.h>
#include <EditorMaterial/MaterialEditorSettings.generated.h>

namespace rocks::editor {

namespace {

constexpr StringView MaterialPreviewShapeTarget = "Editor.MaterialEditor.previewShape";
constexpr StringView MaterialPreviewMeshTarget = "Editor.MaterialEditor.previewMesh";
constexpr StringView MaterialPreviewSlotsTarget = "Editor.MaterialEditor.previewSlots";
// uint64의 십진 글자 수와 끝 문자다.
constexpr usize PreviewSlotsTextBytes = 21;
constexpr StringView MaterialLivePreviewTarget = "Editor.MaterialEditor.livePreview";

StringView NameOf(MaterialPreviewShape shape) noexcept {
    switch (shape) {
    case MaterialPreviewShape::Cylinder:
        return "Cylinder";
    case MaterialPreviewShape::Plane:
        return "Plane";
    case MaterialPreviewShape::Cube:
        return "Cube";
    case MaterialPreviewShape::ShaderBall:
        return "ShaderBall";
    case MaterialPreviewShape::Mesh:
        return "Mesh";
    case MaterialPreviewShape::Sphere:
        break;
    }

    return "Sphere";
}

} // namespace

Result<void> MaterialEditorPreferences::SetPreview(const MaterialPreviewChoice& choice) noexcept {
    const bool isMesh = choice.shape == MaterialPreviewShape::Mesh;
    if (!writer_.IsAttached()) {
        own_.previewShape = choice.shape;
        if (isMesh) {
            own_.previewMesh = choice.mesh;
        }

        return Result<void>::Success();
    }

    // 메시를 먼저 쓴다(도형만 Mesh로 저장된 채 멈추지 않는다).
    if (isMesh && !(Values().previewMesh == choice.mesh)) {
        char storage[AssetId::TextBytes + 1];
        FixedStringBuilder text{Span<char>(storage)};
        if (auto formatted = text.TryAppendFormat("{}", choice.mesh); !formatted) {
            return formatted;
        }

        if (auto written = writer_.Write(MaterialPreviewMeshTarget, text.View()); !written) {
            return written;
        }
    }

    return Values().previewShape == choice.shape
               ? Result<void>::Success()
               : writer_.Write(MaterialPreviewShapeTarget, NameOf(choice.shape));
}

Result<void> MaterialEditorPreferences::SetLivePreview(bool isLive) noexcept {
    if (!writer_.IsAttached()) {
        own_.livePreview = isLive;
        return Result<void>::Success();
    }

    return Values().livePreview == isLive
               ? Result<void>::Success()
               : writer_.Write(MaterialLivePreviewTarget,
                               isLive ? StringView("true") : StringView("false"));
}

Result<void> MaterialEditorPreferences::SetPreviewSlots(uint64 slots) noexcept {
    if (!writer_.IsAttached()) {
        own_.previewSlots = slots;
        return Result<void>::Success();
    }

    if (Values().previewSlots == slots) {
        return Result<void>::Success();
    }

    char storage[PreviewSlotsTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat("{}", slots); !formatted) {
        return formatted;
    }

    return writer_.Write(MaterialPreviewSlotsTarget, text.View());
}

Result<void> MaterialEditorPreferences::Attach(config::ConfigContext& config,
                                               platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<MaterialEditorSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const MaterialEditorSettings*>(value.Value());
    return Result<void>::Success();
}

void MaterialEditorPreferences::Detach() noexcept {
    if (attached_ != nullptr) {
        own_ = *attached_;
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor
