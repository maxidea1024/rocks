#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AssetNoteCell.h"
#include "InputActionAssets.h"
#include "InputFieldCells.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

// Chord Action의 액션 에셋 칸이다(Docs/Design/InputActions 9.6절 — UE UInputTriggerChordAction의
// ChordAction). 데이터에는 액션의 실효 id를 적는데, 에셋으로 고르는 액션의 실효 id는 AssetId다.
namespace rocks::editor {

namespace {

constexpr TextLiteral EmbeddedNoteText =
    Loc("InputEditor.Chord.EmbeddedNote",
        "This is an action stored inside the context ({Id}), not an asset.");
constexpr TextLiteral MissingNoteText =
    Loc("InputEditor.Chord.MissingNote", "The action {Id} cannot be found. Choose another action.");

// 지금 값이다. 대상마다 다르거나 읽지 못하면 0이다.
Guid CurrentAction(const FieldHandle& handle) noexcept {
    SystemAllocator scratch;
    FieldValue value(scratch);
    auto read = handle.Read(value);
    return read && read.Value() == InspectorValueState::Single ? value.guid : Guid{};
}

InspectorEntryStatus StatusOf(const FieldHandle& handle) noexcept {
    SystemAllocator scratch;
    FieldValue value(scratch);
    auto read = handle.Read(value);
    return read && read.Value() == InspectorValueState::Multiple ? InspectorEntryStatus::Mixed
                                                                 : InspectorEntryStatus::Value;
}

// 대상 컨텍스트가 action을 하위 객체로 담고 있는지다.
bool HoldsAction(const FieldHandle& handle, EditorPackageSet& packages,
                 const Guid& action) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    for (const ObjectHandle target : handle.Targets()) {
        auto borrowed = registry.Resolve<input::InputContext>(access, target);
        auto context = borrowed ? borrowed.Value().Get()
                                : Result<input::InputContext*>::Failure(borrowed.Error());
        if (!context) {
            continue;
        }

        for (const ObjectHandle held : context.Value()->actions.View()) {
            auto found = registry.Resolve<input::InputAction>(access, held);
            auto object =
                found ? found.Value().Get() : Result<input::InputAction*>::Failure(found.Error());
            if (object && object.Value()->EffectiveId() == action) {
                return true;
            }
        }
    }

    return false;
}

Text NoteOf(const FieldHandle& handle) noexcept {
    const Guid action = CurrentAction(handle);
    EditorAssetSession* assets = handle.AssetContext().assets;
    if (AssetId{action}.IsNull() || assets == nullptr || !assets->IsOpen() ||
        !AssetNameText(*assets, AssetId{action}).IsEmpty()) {
        return {};
    }

    const bool isHeld = HoldsAction(handle, assets->Packages(), action);
    return Text::Format(Text(isHeld ? EmbeddedNoteText : MissingNoteText),
                        {{"Id", ActionIdText(action)}});
}

} // namespace

Result<InspectorValueCell> MakeChordActionCell(const InspectorValueArgs& args) noexcept {
    const FieldHandle handle = args.handle;
    auto note = AssetNote::Make(
        args, Delegate<Text()>::CreateLambda([handle]() noexcept { return NoteOf(handle); }));
    if (!note) {
        return Result<InspectorValueCell>::Failure(note.Error());
    }

    auto box = InspectorAssetEntryBox::Make(
        args.allocator, AssetRowUi(args),
        {.allowedType = ObjectTypeIdOf<input::InputAction>(),
         .current = Delegate<AssetId()>::CreateLambda(
             [handle]() noexcept { return AssetId{CurrentAction(handle)}; }),
         .onChanged = Delegate<void(AssetId)>::CreateLambda(
             [handle, shown = WeakPtr<AssetNote>(note.Value())](AssetId chosen) noexcept {
                 // 쓰는 사이에 칸이 다시 지어져 이 람다가 사라질 수 있다.
                 const WeakPtr<AssetNote> kept = shown;
                 SystemAllocator scratch;
                 FieldValue value(scratch);
                 value.kind = ValueKind::Guid;
                 value.guid = chosen.value;
                 // 거절은 Inspector가 알린다.
                 (void)handle.Set(value);
                 UpdateNote(kept);
             }),
         .enabled =
             Delegate<bool()>::CreateLambda([handle]() noexcept { return handle.IsEditable(); }),
         .status = Delegate<InspectorEntryStatus()>::CreateLambda(
             [handle]() noexcept { return StatusOf(handle); })});
    if (!box) {
        return Result<InspectorValueCell>::Failure(box.Error());
    }

    return MakeAssetNoteCell(args, box.Value(), note.Value(),
                             Delegate<Result<void>()>::CreateLambda(
                                 [kept = box.Value()]() noexcept { return kept->Refresh(); }));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
