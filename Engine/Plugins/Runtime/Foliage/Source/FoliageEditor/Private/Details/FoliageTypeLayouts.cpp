#include "FoliageTypeLayouts.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../FoliageEditorWorldService.h"
#include "../Mode/FoliageNotification.h"
#include "FoliagePieceRow.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageType.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr StringView TypeCategories[] = {
    "Mesh",        "Actor",           "Painting",  "Placement", "Instance Settings",
    "Scalability", "Virtual Texture", "Collision", "Physics"};
// 인스턴스는 움직이지 않으므로 쓰지 않는 body의 값이다. UE도 이 가운데 아무것도 보이지 않는다.
constexpr StringView UnusedBodyFields[] = {"bodySettings.simulatePhysics",
                                           "bodySettings.startAwake",
                                           "bodySettings.enableGravity",
                                           "bodySettings.overrideMass",
                                           "bodySettings.massInKgOverride",
                                           "bodySettings.massScale",
                                           "bodySettings.centerOfMassOffset",
                                           "bodySettings.inertiaTensorScale",
                                           "bodySettings.updateMassWhenScaleChanges",
                                           "bodySettings.linearDamping",
                                           "bodySettings.angularDamping",
                                           "bodySettings.gyroscopicTorque",
                                           "bodySettings.overrideMaxAngularVelocity",
                                           "bodySettings.maxAngularVelocity",
                                           "bodySettings.continuousCollision",
                                           "bodySettings.smoothEdgeCollisions",
                                           "bodySettings.overrideSolverIterations",
                                           "bodySettings.positionIterations",
                                           "bodySettings.velocityIterations",
                                           "bodySettings.autoWeld",
                                           "bodySettings.notifyRigidBodyCollision",
                                           "bodySettings.generateWakeEvents",
                                           "bodySettings.dofMode",
                                           "bodySettings.lockTranslation",
                                           "bodySettings.lockRotation",
                                           "bodySettings.lockXTranslation",
                                           "bodySettings.lockYTranslation",
                                           "bodySettings.lockZTranslation",
                                           "bodySettings.lockXRotation",
                                           "bodySettings.lockYRotation",
                                           "bodySettings.lockZRotation",
                                           "bodySettings.customDofPlaneNormal"};
constexpr float PieceButtonGap = 4.0f;

constexpr TextLiteral PiecesName = Loc("Foliage.Details.Pieces", "Foliage Meshes");
constexpr TextLiteral PiecesToolTip =
    Loc("Foliage.Details.PiecesToolTip",
        "Static meshes taken from the actor class. The foliage draws these instead of the actor.");
constexpr TextLiteral PieceCountText = Loc(
    "Foliage.Details.PieceCount", "{Count, plural, one {# static mesh} other {# static meshes}}");
constexpr TextLiteral UpdatePiecesText = Loc("Foliage.Details.UpdatePieces", "Update");
constexpr TextLiteral UpdatePiecesToolTip =
    Loc("Foliage.Details.UpdatePiecesToolTip",
        "Takes the static meshes from the actor class again. This needs an open level and does not "
        "work during Tryout.");
constexpr TextLiteral StalePiecesText =
    Loc("Foliage.Details.StalePieces",
        "The actor class has different static meshes now. Update to draw them.");

// 액터 타입인지다.
bool IsActorType(ObjectRegistry& registry, const ObjectHandle& object) noexcept {
    return registry.Resolve<FoliageTypeActor>(registry.OwnerAccess(), object).IsOk();
}

// object가 메시만 그리는 액터 타입이면 적힌 메시의 수다.
Optional<usize> CountPieces(ObjectRegistry& registry, const ObjectHandle& object) noexcept {
    auto type = registry.Resolve<FoliageTypeActor>(registry.OwnerAccess(), object);
    const auto value = type ? type.Value().Get() : Result<FoliageTypeActor*>::Failure(type.Error());
    return value && value.Value()->staticMeshOnly ? Optional<usize>(value.Value()->pieces.Size())
                                                  : Optional<usize>();
}

// 줄의 대상 가운데 메시만 그리는 것이 있는지다. 보기가 값을 읽을 때마다 부르므로, 메시의 수가 줄을
// 지은 때와 다르면 다시 짓게 한다. 레벨이 없거나 Tryout 중이어도 맞는다.
bool ShowsPieces(const FoliagePieceRow& row) noexcept {
    bool isShown = false;
    bool isChanged = false;
    for (usize index = 0; index < row.objects.Size(); ++index) {
        const Optional<usize> pieces = CountPieces(*row.registry, row.objects[index]);
        isShown = isShown || pieces.HasValue();
        isChanged = isChanged || !(pieces == row.pieces[index]);
    }

    if (isChanged) {
        row.refresh.Request();
    }

    return isShown;
}

void UpdatePieces(const FoliagePieceRow& row) noexcept {
    if (row.service == nullptr) {
        return;
    }

    const auto updated = row.service->UpdatePieces(row.types.View());
    if (!updated) {
        Log::Error(LogFoliageEditor, "The foliage meshes could not be updated: {Error}",
                   ErrorCodeName(updated.Error()));
        // 띄우지 못하면 Add가 까닭을 남긴다.
        (void)row.notifications->Add(MakeFoliageNotification(
            {.kind = FoliageEditNoticeKind::EditFailed}, *row.notifications));
    }
}

Result<SharedPtr<ui::Element>> MakePiecesCell(Allocator& allocator,
                                              const SharedPtr<FoliagePieceRow>& row) noexcept {
    const editor::InspectorRowUi& ui = row->ui;
    using Out = Result<SharedPtr<ui::Element>>;
    usize pieceCount = 0;
    for (const Optional<usize>& pieces : row->pieces) {
        pieceCount += pieces.ValueOr(0);
    }

    auto stack = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto count = ui::MakePlainLabel(
        allocator, ui.shaper, PieceCountText.Format({{"Count", static_cast<int64>(pieceCount)}}),
        ui.fontSize);
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator, allocator, ui.shaper);
    if (!stack || !count || !button) {
        return Out::Failure(!stack ? stack.Error() : !count ? count.Error() : button.Error());
    }

    auto built = button.Value()->Initialize(
        {.text = Text(UpdatePiecesText),
         .onClicked = Delegate<void()>::CreateLambda([row]() noexcept { UpdatePieces(*row); }),
         .fontSize = ui.fontSize});
    if (built) {
        built =
            ui::SetTextToolTip(*button.Value(), allocator, ui.shaper, Text(UpdatePiecesToolTip));
    }

    if (built) {
        built = stack.Value()->TryAddSlot(count.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(
            button.Value(), {.before = PieceButtonGap, .alignment = ui::StackAlignment::Center});
    }

    return built ? Out::Success(stack.Value()) : Out::Failure(built.Error());
}

Result<void> LayoutFoliageType(editor::InspectorLayoutBuilder& layout) noexcept {
    auto shown = SortFoliageTypeCategories(layout);
    return shown ? layout.HideField("densityAdjustmentFactor") : Move(shown);
}

} // namespace

Result<void> SortFoliageTypeCategories(editor::InspectorLayoutBuilder& layout) noexcept {
    auto shown = layout.SortCategories(TypeCategories);
    shown = shown ? layout.HideCategory("Reapply") : Move(shown);
    for (const StringView field : UnusedBodyFields) {
        if (!shown) {
            return shown;
        }

        editor::InspectorFieldEdit edit;
        edit.hidden = true;
        shown = layout.EditField(field, Move(edit));
    }

    return shown;
}

FoliageTypeLayouts::~FoliageTypeLayouts() noexcept {
    Release();
}

Result<void> FoliageTypeLayouts::Register(editor::InspectorClassLayouts& layouts,
                                          FoliageEditorWorldService& service,
                                          editor::EditorNotifications& notifications) noexcept {
    if (layouts_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    layouts_ = &layouts;
    service_ = &service;
    notifications_ = &notifications;
    auto registered = layouts.Register(TypeIdOf<FoliageType>(), Owner, &LayoutFoliageType);
    if (registered) {
        registered = layouts.Register(ObjectTypeIdOf<FoliageTypeActor>(), Owner,
                                      editor::InspectorClassLayoutCall::CreateRaw(
                                          this, &FoliageTypeLayouts::LayoutActorType));
    }

    if (!registered) {
        Release();
    }

    return registered;
}

void FoliageTypeLayouts::Release() noexcept {
    if (layouts_ == nullptr) {
        return;
    }

    (void)layouts_->UnregisterOwner(Owner);
    // 이미 지은 줄이 남아 있을 수 있다.
    service_->Pieces().Release();
    layouts_ = nullptr;
    service_ = nullptr;
    notifications_ = nullptr;
}

Result<void> FoliageTypeLayouts::LayoutActorType(editor::InspectorLayoutBuilder& layout) noexcept {
    // 손으로 고치는 값이 아니다. 아래의 줄이 대신한다.
    auto shown = layout.HideField("pieces");
    shown = shown ? layout.HideField("pieceMaterials") : Move(shown);
    const editor::InspectorRowUi& ui = layout.RowUi();
    if (!shown || ui.assets.assets == nullptr || !ui.shaper) {
        return shown;
    }

    auto row = SharedPtr<FoliagePieceRow>::TryMake(FoliageAllocator());
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    FoliagePieceRow& state = *row.Value();
    const EditorPackageSet& packages = ui.assets.assets->Packages();
    state.service = service_;
    state.notifications = notifications_;
    state.registry = &layout.Registry();
    state.ui = ui;
    state.refresh = layout.RefreshRequest();
    auto kept = state.objects.TryAppend(layout.Targets());
    for (const ObjectHandle& target : layout.Targets()) {
        kept = kept ? state.pieces.TryPushBack(CountPieces(layout.Registry(), target)) : Move(kept);
        const auto package = layout.Registry().GetOutermost(layout.Access(), target);
        const EditorPackageInfo* const info =
            package ? packages.FindByPackage(package.Value()) : nullptr;
        if (kept && info != nullptr && IsActorType(layout.Registry(), target)) {
            kept = state.types.TryPushBack(info->id);
        }
    }

    if (kept) {
        kept = service_->Pieces().Follow(row.Value());
    }

    if (!kept) {
        return kept;
    }

    bool isStale = false;
    for (const AssetId& type : state.types) {
        isStale = isStale || service_->Pieces().IsStale(type);
    }

    editor::InspectorCustomRow pieces;
    pieces.tag = PiecesRowTag;
    pieces.name = Text(PiecesName);
    pieces.toolTip = Text(PiecesToolTip);
    pieces.nameWarning = isStale ? Text(StalePiecesText) : Text();
    pieces.afterFields = true;
    pieces.editsTargets = true;
    pieces.enabled = Delegate<bool()>::CreateLambda([row = row.Value()]() noexcept {
        return row->service != nullptr && row->service->CanUpdatePieces();
    });
    pieces.makeValue = editor::InspectorRowFactory::CreateLambda(
        [row = row.Value()](Allocator& cells) noexcept { return MakePiecesCell(cells, row); });
    // 값이 바뀔 때마다 보기가 다시 묻는다.
    pieces.visible = Delegate<bool()>::CreateLambda(
        [row = row.Value()]() noexcept { return ShowsPieces(*row); });
    return layout.AddCustomRow(PiecesCategory, Move(pieces));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
