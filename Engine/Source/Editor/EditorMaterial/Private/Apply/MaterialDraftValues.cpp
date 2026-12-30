#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialDraftValues.h"

#include "../EditorMaterialLog.h"
#include "../Parameters/MaterialParameterList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>

namespace rocks::editor {

namespace {

// 장면이 값만 바꿔 다시 그릴 수 있는 종류다.
bool IsNumeric(material::MaterialParameterType type) noexcept {
    return type == material::MaterialParameterType::Scalar ||
           type == material::MaterialParameterType::Vector ||
           type == material::MaterialParameterType::DoubleVector ||
           type == material::MaterialParameterType::DynamicBool;
}

} // namespace

MaterialDraftTarget MakeShellDraftTarget(ShellSceneRendering* scenes) noexcept {
    MaterialDraftTarget target;
    if (scenes == nullptr) {
        return target;
    }

    target.set = Delegate<Result<void>(AssetId, Span<const MaterialDraftDefault>)>::CreateLambda(
        [scenes](AssetId asset, Span<const MaterialDraftDefault> drafts) noexcept {
            return scenes->SetDraftDefaults(asset, drafts);
        });
    target.release = Delegate<void(AssetId)>::CreateLambda(
        [scenes](AssetId asset) noexcept { scenes->ReleaseDraftDefaults(asset); });
    return target;
}

void MaterialDraftValues::Start(AssetId asset, const material::MaterialNodeCatalog& catalog,
                                MaterialDraftTarget&& target, uint64 revision) noexcept {
    asset_ = asset;
    catalog_ = &catalog;
    target_ = Move(target);
    revision_ = revision;
}

void MaterialDraftValues::Update(const nodegraph::GraphReadView& view, uint64 revision,
                                 bool isDragging) noexcept {
    if (!target_.set.IsBound()) {
        return;
    }

    revision_ = revision;
    checksAfterDrag_ = isDragging;
    if (Collect(view)) {
        Send();
    }
}

void MaterialDraftValues::Skip(uint64 revision) noexcept {
    revision_ = revision;
    checksAfterDrag_ = false;
}

void MaterialDraftValues::Stop(const nodegraph::GraphReadView* view) noexcept {
    if (isSent_) {
        if (view == nullptr || !Collect(*view)) {
            drafts_.Clear();
        }

        Send();
        target_.release.ExecuteIfBound(asset_);
        isSent_ = false;
    }

    target_ = {};
}

Result<void> MaterialDraftValues::Collect(const nodegraph::GraphReadView& view) noexcept {
    drafts_.Clear();
    Array<MaterialParameterEntry> entries(allocator_);
    Result<void> collected = CollectMaterialParameters(allocator_, view, *catalog_, entries);
    for (usize index = 0; collected && index < entries.Size(); ++index) {
        const MaterialParameterEntry& entry = entries[index];
        // 커브 아틀라스의 행 번호는 그래프에 없다. 적용해야 바뀐다.
        if (!IsNumeric(entry.type) || entry.usesAtlasRow) {
            continue;
        }

        MaterialDraftDefault draft;
        draft.owner = asset_;
        draft.parameterId = entry.parameterId;
        draft.type = entry.type;
        for (usize channel = 0; channel < material::MaterialParameterComponents; ++channel) {
            draft.values[channel] = entry.defaults[channel];
        }

        collected = drafts_.TryPushBack(draft);
    }

    if (!collected) {
        Log::Error(LogEditorMaterial,
                   "The edited default values of the material {Asset} could not be read ({Error})",
                   asset_, ErrorCodeName(collected.Error()));
    }

    return collected;
}

void MaterialDraftValues::Send() noexcept {
    isSent_ = true;
    const Result<void> sent = target_.set.Execute(asset_, drafts_.View());
    // 연결이 없는 셸에는 값을 보일 장면도 없다.
    const bool isFailing = !sent && sent.Error() != ErrorCode::NotReady;
    if (isFailing && !isFailing_) {
        Log::Error(LogEditorMaterial,
                   "The edited default values of the material {Asset} could not be shown in the "
                   "level ({Error})",
                   asset_, ErrorCodeName(sent.Error()));
    }

    isFailing_ = isFailing;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
