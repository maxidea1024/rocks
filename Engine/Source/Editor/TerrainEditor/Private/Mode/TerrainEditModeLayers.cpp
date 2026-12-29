// 지형 편집 모드의 edit layer(Docs/Design/Terrain 8.11.2절, 8.11.4절): 고른 layer, 목록의 명령,
// 도구가 쓸 layer를 찾거나 만들기.
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditLayers/TerrainEditLayerEditing.h"
#include "../EditLayers/TerrainEditLayerList.h"
#include "../EditLayers/TerrainEditLayerText.h"
#include "../Layers/TerrainPaintLayerEditing.h"
#include "../ScriptBrush/TerrainScriptBrushEditing.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTable.h"

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Object/EditorDisplayText.h>

namespace rocks {

// 자리를 묻는 동안의 layer와 기다리는 쪽이다. 놓으면 답을 듣지 않는다.
struct TerrainEditMode::PlaceQuestion {
    Guid layer{};
    EditLayerCallback done;
};

Guid TerrainEditMode::EditLayer() const noexcept {
    return target_->EditLayer();
}

void TerrainEditMode::SetEditLayer(const Guid& layer) noexcept {
    if (layer == EditLayer()) {
        // 고르지 않아 맨 아래 layer를 쓰고 있었을 수도 있다. 이제부터는 차례가 바뀌어도 이 layer다.
        target_->SetEditLayer(layer);
        return;
    }

    FinishPress();
    ForgetEditNotices();
    target_->SetEditLayer(layer);
    RefreshBrush();
    modes_.RequestUpdate();
}

void TerrainEditMode::ForgetEditNotices() noexcept {
    editLayers_->ForgetNotice();
    layers_->ForgetNotice();
    scriptBrushes_->ForgetNotice();
}

Result<void> TerrainEditMode::MakeEditLayers(const editor::PanelServices& services) noexcept {
    TerrainEditLayerEditing::Queries queries;
    queries.block =
        Delegate<TerrainEditBlock()>::CreateLambda([this]() noexcept { return ModeBlock(); });
    queries.target = Delegate<TerrainToolTargetType()>::CreateLambda(
        [this]() noexcept { return LayerTargetType(); });
    // Start가 열린 레벨을 보았다.
    auto layers = UniquePtr<TerrainEditLayerEditing>::TryMake(allocator_, *target_, *preferences_,
                                                              service_, *services.levels,
                                                              Move(queries), MakeRunnerCalls());
    auto list = UniquePtr<TerrainEditLayerList>::TryMake(allocator_, *target_);
    if (!layers || !list) {
        return Result<void>::Failure(!layers ? layers.Error() : list.Error());
    }

    editLayers_ = Move(layers.Value());
    editLayerList_ = Move(list.Value());
    return Result<void>::Success();
}

bool TerrainEditMode::ShowsEditLayers() const noexcept {
    return kind_ != TerrainToolKind::New && !IsTerrainMaskTool(kind_) && target_->HasOwner();
}

void TerrainEditMode::InspectEditLayer(const Guid& layer) noexcept {
    // 화면의 목록은 한 프레임 늦을 수 있다.
    TerrainEditLayerList now(*target_);
    if (!now.Refresh(LayerTargetType())) {
        return;
    }

    if (const TerrainEditLayerEntry* entry = now.Find(layer)) {
        // 모드가 끝나거나 다른 지형으로 옮기면 레벨 선택으로 돌아간다.
        isInspecting_ = true;
        services_->levels->RequestInspect(Span<const ObjectHandle>(&entry->object, 1));
    }
}

// --- 도구가 쓰는 layer

void TerrainEditMode::FindOrCreateEditLayer(Name name, TypeId kind, const ui::Element& from,
                                            EditLayerCallback&& done) noexcept {
    // undo가 남긴 것을 먼저 정리한다. 대상이 바뀔 수 있다.
    FinishPress();
    RefreshStale();
    // 앞에 물은 것이 남아 있으면 그대로 둔 것으로 끝낸다. 그 done은 다시 묻거나 모드를 끝낼 수
    // 있으므로 이 요청을 마친 뒤에 부르고, 부른 뒤에는 이 객체를 쓰지 않는다.
    const SharedPtr<PlaceQuestion> asked = Move(placeQuestion_);
    placeQuestion_ = {};
    const Guid askedLayer = asked && HasEditLayer(asked->layer) ? asked->layer : Guid{};
    MakeToolEditLayer(name, kind, from, Move(done));
    if (asked) {
        asked->done.ExecuteIfBound(askedLayer);
    }
}

void TerrainEditMode::MakeToolEditLayer(Name name, TypeId kind, const ui::Element& from,
                                        EditLayerCallback&& done) noexcept {
    TerrainEditLayerList now(*target_);
    // 읽지 못한 까닭은 로그에 있다.
    const bool isRead = now.Refresh(LayerTargetType()).IsOk();
    for (const TerrainEditLayerEntry& entry : now.Entries()) {
        if (!(entry.name == name)) {
            continue;
        }

        World& world = target_->GetWorld();
        auto type = world.Objects().AcquireType(world.Access(), entry.object);
        const bool isUsable = type && type.Value().IsA(kind);
        if (!type) {
            Log::Error(LogTerrainEditor, "The type of edit layer {Name} could not be read: {Error}",
                       entry.nameText.View(), ErrorCodeName(type.Error()));
            prompter_->ShowRefusal(from, services_->shaper, TerrainEditLayerFailedText());
        } else if (!isUsable) {
            auto wanted = Types().Acquire(kind);
            auto wantedName = wanted ? TypeDisplayName(wanted.Value().Schema())
                                     : Result<Text>::Failure(wanted.Error());
            if (!wantedName) {
                Log::Error(LogTerrainEditor,
                           "The name of an edit layer type could not be read: {Error}",
                           ErrorCodeName(wantedName.Error()));
            }

            // 무효인 Text는 글의 인자로 쓸 수 없다.
            prompter_->ShowRefusal(from, services_->shaper,
                                   wantedName
                                       ? TerrainEditLayerOtherKindText(entry, wantedName.Value())
                                       : TerrainEditLayerFailedText());
        }

        done.ExecuteIfBound(isUsable ? entry.layer : Guid{});
        return;
    }

    const Guid made = isRead ? editLayers_->CreateNamed(kind, name) : Guid{};
    if (made == Guid{}) {
        const Optional<TerrainEditNotice>& notice = editLayers_->Notice();
        Text message = isRead && notice ? notice->message.Clone() : TerrainEditLayerFailedText();
        editLayers_->ForgetNotice();
        prompter_->ShowRefusal(from, services_->shaper, Move(message));
        done.ExecuteIfBound(Guid{});
        return;
    }

    if (editLayers_->Settings().showDialogForAutomaticLayerCreation) {
        AskEditLayerPlace(made, from, Move(done));
    } else {
        done.ExecuteIfBound(made);
    }
}

void TerrainEditMode::AskEditLayerPlace(const Guid& made, const ui::Element& from,
                                        EditLayerCallback&& done) noexcept {
    TerrainEditLayerList now(*target_);
    const Result<void> read = now.Refresh(LayerTargetType());
    auto question = read ? SharedPtr<PlaceQuestion>::TryMake(allocator_)
                         : Result<SharedPtr<PlaceQuestion>>::Failure(read.Error());
    if (!question) {
        Log::Error(LogTerrainEditor,
                   "The place of a new edit layer could not be asked; the layer stays on top: "
                   "{Error}",
                   ErrorCodeName(question.Error()));
        done.ExecuteIfBound(made);
        return;
    }

    placeQuestion_ = Move(question.Value());
    placeQuestion_->layer = made;
    placeQuestion_->done = Move(done);
    const WeakPtr<PlaceQuestion> weak = placeQuestion_;
    const auto placed = [this, weak](const Guid& target) noexcept {
        // 모드가 끝났거나 다른 물음이 이었으면 이 답은 쓰지 않는다.
        if (weak.Lock()) {
            AnswerEditLayerPlace(target);
        }
    };
    if (!prompter_->AskEditLayerPlace(from, services_->shaper, now.Entries(), made,
                                      Delegate<void(const Guid&)>::CreateLambda(placed))) {
        AnswerEditLayerPlace(Guid{});
    }
}

void TerrainEditMode::AnswerEditLayerPlace(const Guid& target) noexcept {
    // done이 다시 묻거나 모드를 끝낼 수 있다. 먼저 옮기고, 부른 뒤에는 이 객체를 쓰지 않는다.
    const SharedPtr<PlaceQuestion> asked = Move(placeQuestion_);
    placeQuestion_ = {};
    if (!asked) {
        return;
    }

    const bool isHere = HasEditLayer(asked->layer);
    if (isHere && !(target == Guid{})) {
        // 옮기지 못한 까닭은 목록 아래에 남는다. layer는 만든 자리에 있다.
        (void)editLayers_->Place(asked->layer, target);
    }

    asked->done.ExecuteIfBound(isHere ? asked->layer : Guid{});
}

bool TerrainEditMode::HasEditLayer(const Guid& layer) const noexcept {
    TerrainEditLayerList now(*target_);
    return now.Refresh(LayerTargetType()) && now.Find(layer) != nullptr;
}

TypeRegistry& TerrainEditMode::Types() const noexcept {
    return target_->GetWorld().Objects().Types();
}

TerrainEditRunner::Calls TerrainEditMode::MakeRunnerCalls() noexcept {
    TerrainEditRunner::Calls calls;
    calls.begin = Delegate<TerrainEditBlock()>::CreateLambda([this]() noexcept {
        FinishPress();
        // undo가 남긴 병합을 먼저 한다. 대상이 바뀔 수 있다.
        RefreshStale();
        return ModeBlock();
    });
    calls.end = Delegate<void()>::CreateLambda([this]() noexcept {
        RefreshBrush();
        modes_.RequestUpdate();
    });
    return calls;
}

bool TerrainEditMode::IsDraggingLayerAlpha() const noexcept {
    return editLayers_ != nullptr && editLayers_->IsDraggingAlpha();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
