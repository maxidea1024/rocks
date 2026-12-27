#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AssetNoteCell.h"
#include "EditorInputActionsLog.h"
#include "InputCurveAssets.h"
#include "InputFieldCells.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <UiFramework/Layout/Frame.h>

// 응답 커브와 진동 채널 커브의 커브 에셋 칸이다(Docs/Design/InputActions 9.6절 — UE
// FRuntimeFloatCurve::ExternalCurve). 데이터는 에셋을 목록(curveAssets)의 번호로 적으므로 목록과
// 번호를 한 편집으로 쓴다.
namespace rocks::editor {

namespace {

constexpr TextLiteral InlineCurveText =
    Loc("InputEditor.Curve.Inline", "Uses the curve stored in this asset ({Count} keys).");
constexpr TextLiteral BrokenCurveText =
    Loc("InputEditor.Curve.Broken",
        "The curve asset is not valid ({Error}). Choose it again or clear it.");

EditorPackageSet* PackagesOf(const FieldHandle& handle) noexcept {
    EditorAssetSession* assets = handle.AssetContext().assets;
    return assets != nullptr && assets->IsOpen() ? &assets->Packages() : nullptr;
}

// 대상의 커브 에셋이다.
struct CurveValue {
    ObjectHandle curve{};
    // 대상마다 다르다.
    bool isMixed = false;
};

Result<CurveValue> CurrentCurve(const FieldHandle& handle) noexcept {
    using Curve = Result<CurveValue>;
    EditorPackageSet* packages = PackagesOf(handle);
    const Result<InputCurveSlotPath> slot = InputCurveSlotOf(handle.Path());
    if (packages == nullptr || !slot) {
        return Curve::Failure(slot ? ErrorCode::NotReady : slot.Error());
    }

    ObjectHandle shared{};
    bool isFirst = true;
    for (const ObjectHandle target : handle.Targets()) {
        const Result<ObjectHandle> curve = ReadInputCurveAsset(
            packages->Registry(), packages->Access(), target, slot.Value().View());
        if (!curve) {
            return Curve::Failure(curve.Error());
        }

        if (!isFirst && curve.Value() != shared) {
            return Curve::Success({.isMixed = true});
        }

        shared = curve.Value();
        isFirst = false;
    }

    return Curve::Success({.curve = shared});
}

InspectorEntryStatus StatusOf(const FieldHandle& handle) noexcept {
    const Result<CurveValue> value = CurrentCurve(handle);
    if (!value) {
        // 목록 밖의 번호다. None으로 보이면 비울 수 없다.
        return InspectorEntryStatus::Missing;
    }

    return value.Value().isMixed ? InspectorEntryStatus::Mixed : InspectorEntryStatus::Value;
}

Text NoteOf(const FieldHandle& handle) noexcept {
    const Result<CurveValue> curve = CurrentCurve(handle);
    if (!curve) {
        return Text::Format(Text(BrokenCurveText),
                            {{"Error", Text::FromValue(ErrorCodeName(curve.Error()))}});
    }

    // 커브를 이 화면에서 고칠 수 없으므로, 적힌 커브가 있으면 칸이 비어 보여도 쓰인다고 알린다.
    const Span<const ObjectHandle> targets = handle.Targets();
    EditorPackageSet* packages = PackagesOf(handle);
    if (!curve.Value().curve.IsNull() || targets.Size() != 1 || packages == nullptr) {
        return {};
    }

    const Result<usize> keys =
        InputCurveKeyCount(packages->Registry(), packages->Access(), targets[0], handle.Path());
    return keys && keys.Value() > 0
               ? Text::Format(Text(InlineCurveText), {{"Count", static_cast<uint64>(keys.Value())}})
               : Text();
}

void ChooseCurve(const FieldHandle& handle, ObjectHandle curve) noexcept {
    EditorPackageSet* packages = PackagesOf(handle);
    const Result<InputCurveSlotPath> slot = InputCurveSlotOf(handle.Path());
    const Span<const ObjectHandle> targets = handle.Targets();
    if (packages == nullptr || !slot || targets.IsEmpty()) {
        return;
    }

    ObjectRegistry& registry = packages->Registry();
    const ObjectAccessContext access = packages->Access();
    const Result<InputCurveFields> fields = InputCurveFieldsOf(registry, access, targets[0]);
    if (!fields) {
        Log::Warning(LogEditorInputActions, "The curve asset could not be changed ({Error})",
                     ErrorCodeName(fields.Error()));
        return;
    }

    const PropertyPath path = slot.Value().View();
    const auto change = [&](ObjectHandle object) noexcept {
        return WriteInputCurveAsset(registry, access, object, path, curve);
    };
    // 명령의 거절은 Inspector가 알린다.
    auto changed = handle.EditTargets(
        fields.Value().ids,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&change](ObjectHandle object, uint32) noexcept { return change(object); }),
        {});
    if (!changed) {
        Log::Warning(LogEditorInputActions, "The curve asset could not be changed ({Error})",
                     ErrorCodeName(changed.Error()));
    }
}

// 커브 에셋 목록이 없는 객체에 든 커브다. 고를 수 있는 것이 없다.
Result<InspectorValueCell> MakeEmptyCell(Allocator& allocator) noexcept {
    auto blank = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    return blank ? Result<InspectorValueCell>::Success({.element = blank.Value()})
                 : Result<InspectorValueCell>::Failure(blank.Error());
}

} // namespace

Result<InspectorValueCell> MakeInputCurveCell(const InspectorValueArgs& args) noexcept {
    const FieldHandle handle = args.handle;
    EditorPackageSet* packages = PackagesOf(handle);
    const Span<const ObjectHandle> targets = handle.Targets();
    if (packages == nullptr || targets.IsEmpty() ||
        !InputCurveFieldsOf(packages->Registry(), packages->Access(), targets[0])) {
        return MakeEmptyCell(args.allocator);
    }

    auto note = AssetNote::Make(
        args, Delegate<Text()>::CreateLambda([handle]() noexcept { return NoteOf(handle); }));
    if (!note) {
        return Result<InspectorValueCell>::Failure(note.Error());
    }

    auto box = InspectorObjectEntryBox::Make(
        args.allocator, AssetRowUi(args),
        {.allowedType = ObjectTypeIdOf<FloatCurveAsset>(),
         .current = Delegate<ObjectHandle()>::CreateLambda([handle]() noexcept {
             const Result<CurveValue> value = CurrentCurve(handle);
             return value ? value.Value().curve : ObjectHandle{};
         }),
         .onChanged = Delegate<void(ObjectHandle)>::CreateLambda(
             [handle, shown = WeakPtr<AssetNote>(note.Value())](ObjectHandle curve) noexcept {
                 // 쓰는 사이에 칸이 다시 지어져 이 람다가 사라질 수 있다.
                 const WeakPtr<AssetNote> kept = shown;
                 ChooseCurve(handle, curve);
                 UpdateNote(kept);
             }),
         .enabled = Delegate<bool()>::CreateLambda(
             [handle]() noexcept { return handle.CanEditTargets(); }),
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
