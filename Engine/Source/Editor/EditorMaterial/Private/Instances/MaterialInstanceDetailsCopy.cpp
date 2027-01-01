#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceDetails.h"

#include "../EditorMaterialLog.h"
#include "../MaterialReferenceCell.h"
#include "MaterialInstanceEditing.h"
#include "MaterialInstanceRow.h"
#include "MaterialInstanceValueText.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetReferenceText.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

// 묶음의 값 복사와 붙여 넣기다(Docs/Design/MaterialEditor 15.5절 7 — UE 묶음 머리의 Copy·Paste).
namespace rocks::editor {

namespace {

// undo에 남는 이름이다(UE PasteMaterialInstanceParameters).
constexpr StringView PasteValuesTitle = "Paste Material Instance Parameters";
constexpr TextLiteral ValuesNotCopiedText =
    Loc("MaterialEditor.Instance.ValuesNotCopied",
        "{Count, plural, one {# value was} other {# values were}} not copied because the asset is "
        "missing.");
constexpr TextLiteral ValuesNotReadText =
    Loc("MaterialEditor.Instance.ValuesNotRead",
        "{Count, plural, one {# copied value does not fit its parameter and was} other {# copied "
        "values do not fit their parameters and were}} not pasted.");
constexpr TextLiteral NothingPastedText =
    Loc("MaterialEditor.Instance.NothingPasted",
        "None of the copied parameters is in this group. Nothing was pasted.");
constexpr TextLiteral PasteFailedText =
    Loc("MaterialEditor.Instance.PasteFailed", "The copied values could not be pasted ({Error}).");

// cell에 둘 수 있는 에셋 형식이다.
TypeId AssetTypeOf(MaterialInstanceCell cell) noexcept {
    using material::MaterialAssetReferenceRole;
    switch (cell) {
    case MaterialInstanceCell::Texture:
        return MaterialReferenceRoleType(MaterialAssetReferenceRole::Texture);
    case MaterialInstanceCell::SparseVolumeTexture:
        return MaterialReferenceRoleType(MaterialAssetReferenceRole::SparseVolumeTexture);
    case MaterialInstanceCell::VirtualTexture:
        return MaterialReferenceRoleType(MaterialAssetReferenceRole::VirtualTexture);
    case MaterialInstanceCell::Font:
        return MaterialReferenceRoleType(MaterialAssetReferenceRole::Font);
    case MaterialInstanceCell::Curve:
        return MaterialReferenceRoleType(MaterialAssetReferenceRole::ColorCurve);
    default:
        return TypeId{};
    }
}

Result<void> WriteAssetText(EditorAssetSession& assets, TypeRegistry& types, AssetId asset,
                            String& out) noexcept {
    auto entry = assets.Service().Index().FindById(asset);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    auto lease = types.Acquire(entry.Value()->type);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const TypeSchema& schema = lease.Value().Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return FormatAssetReference(StringView(name.Data(), name.Size()), entry.Value()->path.View(),
                                out);
}

Result<AssetId> ReadAssetText(EditorAssetSession& assets, TypeRegistry& types, Allocator& allocator,
                              StringView text, MaterialInstanceCell cell) noexcept {
    using AssetResult = Result<AssetId>;
    const Result<AssetReferenceParts> parts = ParseAssetReference(text);
    if (!parts) {
        return AssetResult::Failure(parts.Error());
    }

    auto path = ParseLogicalPath(allocator, parts.Value().path, nullptr);
    if (!path) {
        return AssetResult::Failure(ErrorCode::InvalidArgument);
    }

    auto entry = assets.Service().Index().FindByPath(path.Value());
    if (!entry) {
        return AssetResult::Failure(entry.Error());
    }

    const Result<bool> fits = types.IsA(entry.Value()->type, AssetTypeOf(cell));
    if (!fits || !fits.Value()) {
        return AssetResult::Failure(fits ? ErrorCode::TypeMismatch : fits.Error());
    }

    return AssetResult::Success(entry.Value()->id);
}

} // namespace

MaterialInstanceAssetText MaterialInstanceDetails::AssetText() const noexcept {
    MaterialInstanceAssetText text;
    EditorAssetSession* assets = args_.details.assets;
    if (assets == nullptr) {
        return text;
    }

    // 부르는 동안만 쓴다.
    TypeRegistry* types = &args_.packages->Registry().Types();
    Allocator* allocator = &allocator_;
    text.write = Delegate<Result<void>(AssetId, String&)>::CreateLambda(
        [assets, types](AssetId asset, String& out) noexcept {
            return WriteAssetText(*assets, *types, asset, out);
        });
    text.read = Delegate<Result<AssetId>(StringView, MaterialInstanceCell)>::CreateLambda(
        [assets, types, allocator](StringView written, MaterialInstanceCell cell) noexcept {
            return ReadAssetText(*assets, *types, *allocator, written, cell);
        });
    return text;
}

void MaterialInstanceDetails::CopyGroup(usize group) noexcept {
    if (args_.editing == nullptr || group >= groups_.Size() ||
        args_.platform.writeClipboardText == nullptr) {
        return;
    }

    Array<usize> rows(allocator_);
    String text(allocator_);
    Result<void> copied = CollectMaterialInstanceGroupRows(groups_.View(), group, rows);
    usize unwritten = 0;
    if (copied) {
        const Result<usize> written =
            WriteMaterialInstanceValues(args_.editing->Rows(), rows.View(), AssetText(), text);
        copied = written ? Result<void>::Success() : Result<void>::Failure(written.Error());
        unwritten = written ? written.Value() : 0;
    }

    if (copied) {
        copied = args_.platform.writeClipboardText(text.View());
    }

    if (!copied) {
        Log::Error(LogEditorMaterial, "The parameters of the group could not be copied ({Error})",
                   ErrorCodeName(copied.Error()));
    } else if (unwritten > 0) {
        Log::Warning(LogEditorMaterial,
                     "{Count} values were not copied because their assets are missing",
                     static_cast<uint64>(unwritten));
        args_.notify.ExecuteIfBound(
            Text::Format(Text(ValuesNotCopiedText), {{"Count", static_cast<uint64>(unwritten)}}));
    }
}

bool MaterialInstanceDetails::CanPaste() const noexcept {
    if (IsReadOnly() || args_.platform.readClipboardText == nullptr) {
        return false;
    }

    String text(allocator_);
    return args_.platform.readClipboardText(text) && HasMaterialInstanceValues(text.View());
}

void MaterialInstanceDetails::PasteGroup(usize group) noexcept {
    if (args_.platform.readClipboardText == nullptr || !FlushRows(group)) {
        return;
    }

    Array<usize> rows(allocator_);
    String text(allocator_);
    MaterialInstanceValueEdits read(allocator_);
    Result<void> pasted = CollectMaterialInstanceGroupRows(groups_.View(), group, rows);
    if (pasted) {
        pasted = args_.platform.readClipboardText(text);
    }

    if (pasted) {
        pasted = ReadMaterialInstanceValues(args_.editing->Rows(), rows.View(), text.View(),
                                            AssetText(), read);
    }

    // 쓰면 줄과 묶음이 새것으로 바뀔 수 있다.
    if (pasted && !read.edits.IsEmpty()) {
        pasted = args_.editing->WriteRows(read.edits.View(), PasteValuesTitle);
    }

    Text problem;
    if (!pasted) {
        Log::Error(LogEditorMaterial, "The copied values could not be pasted ({Error})",
                   ErrorCodeName(pasted.Error()));
        problem = Text::Format(Text(PasteFailedText),
                               {{"Error", Text::FromValue(ErrorCodeName(pasted.Error()))}});
    } else if (read.unreadable > 0) {
        Log::Warning(LogEditorMaterial,
                     "{Count} copied values do not fit their parameters and were not pasted",
                     static_cast<uint64>(read.unreadable));
        problem = Text::Format(Text(ValuesNotReadText),
                               {{"Count", static_cast<uint64>(read.unreadable)}});
    } else if (read.edits.IsEmpty()) {
        problem = Text(NothingPastedText);
    }

    if (problem.IsValid()) {
        args_.notify.ExecuteIfBound(Move(problem));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
