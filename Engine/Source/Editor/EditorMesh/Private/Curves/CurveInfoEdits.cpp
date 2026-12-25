#include "CurveInfoEdits.h"

#include "../EditorMeshLog.h"
#include "../MeshNotice.h"
#include "../NoneName.h"
#include "CurveInfoClip.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace curve_info_edits_file {

namespace {

constexpr TextLiteral InvalidNameText =
    Loc("AnimCurves.InvalidName", "The name \"{InvalidName}\" is invalid or already used.");
constexpr TextLiteral EditFailedText =
    Loc("AnimCurves.EditFailed", "The curves could not be changed.");
constexpr TextLiteral CopyFailedText =
    Loc("AnimCurves.CopyFailed", "The curves could not be copied.");

constexpr StringView AddTitle = "Add Curve Metadata";
constexpr StringView RenameTitle = "Rename Curve Metadata";
constexpr StringView DeleteTitle = "Remove Curve Metadata";
constexpr StringView MorphFlagTitle = "Set Curve Morph Target Flag";
constexpr StringView MaterialFlagTitle = "Set Curve Material Flag";
constexpr StringView LinksTitle = "Set Curve Bone Links";
constexpr StringView PasteTitle = "Paste Curves";

SkeletonCurveInfo* FindCurve(Array<SkeletonCurveInfo>& curves, Name name) noexcept {
    for (SkeletonCurveInfo& curve : curves) {
        if (curve.name == name) {
            return &curve;
        }
    }

    return nullptr;
}

// 목록에 보이지 않는 것을 버린다: 이름이 없는 것과 앞의 것과 이름이 겹치는 것이다.
void DropHidden(Array<SkeletonCurveInfo>& curves) noexcept {
    for (usize index = 0; index < curves.Size();) {
        const Name name = curves[index].name;
        if (name.IsNone() || FindCurve(curves, name) != &curves[index]) {
            (void)curves.TryRemoveAt(index);
        } else {
            ++index;
        }
    }
}

// pasted를 붙여도 curve의 값이 그대로인지다. 붙여넣기는 있는 이름의 대소문자를 바꾸지 않는다.
bool KeepsValues(const CurveInfoItem* curve, const SkeletonCurveInfo& pasted) noexcept {
    return curve != nullptr && IsSameCurveValues(curve->info, pasted);
}

bool Contains(Span<const Name> names, Name wanted) noexcept {
    for (const Name name : names) {
        if (name == wanted) {
            return true;
        }
    }

    return false;
}

Text InvalidName(StringView typed) noexcept {
    return InvalidNameText.Format({{"InvalidName", Text::FromValue(typed)}});
}

} // namespace

} // namespace curve_info_edits_file

using namespace curve_info_edits_file;

Result<void> CurveInfoEdits::Start(StartArgs&& args) noexcept {
    if (args.document == nullptr || args.owner.IsNull() || !args.state) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.document != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    return Result<void>::Success();
}

void CurveInfoEdits::Release() noexcept {
    args_ = {};
}

NamePool* CurveInfoEdits::Names() const noexcept {
    return args_.document != nullptr ? args_.document->History().Registry().Names() : nullptr;
}

bool CurveInfoEdits::CanEdit() const noexcept {
    if (args_.document == nullptr || args_.packages == nullptr || args_.document->IsReadOnly()) {
        return false;
    }

    // EditRecorded가 거절할 패키지면 미리 꺼 둔다.
    const auto outermost =
        args_.packages->Registry().GetOutermost(args_.packages->Access(), args_.owner);
    const EditorPackageInfo* const info =
        outermost ? args_.packages->FindByPackage(outermost.Value()) : nullptr;
    return info != nullptr && !info->readOnly && !info->writeProtected;
}

Result<void> CurveInfoEdits::NotifyFailed(StringView action, ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "{Action} failed: {Error}", action, ErrorCodeName(error));
    ShowMeshNotice(allocator_, args_.window, Text(EditFailedText));
    return Result<void>::Failure(error);
}

Result<void> CurveInfoEdits::Edit(StringView title, const CurveInfoWriter& write) noexcept {
    if (!CanEdit()) {
        return NotifyFailed(title, ErrorCode::PermissionDenied);
    }

    TransactionHistory& history = args_.document->History();
    const ObjectHandle owner = args_.owner;
    const CurveInfoWriter writeShown =
        CurveInfoWriter::CreateLambda([&write](Array<SkeletonCurveInfo>& curves) noexcept {
            DropHidden(curves);
            return write.Execute(curves);
        });
    const auto edited =
        EditRecorded(history, *args_.packages, title, Span<const ObjectHandle>(&owner, 1),
                     RecordedWrite::CreateLambda([&history, &writeShown, owner]() noexcept {
                         return WriteCurveInfos(history, owner, writeShown);
                     }));
    return edited ? Result<void>::Success() : NotifyFailed(title, edited.Error());
}

Result<void> CurveInfoEdits::CopyNameText(Name name, String& out) const noexcept {
    if (name.IsNone()) {
        return out.TryAssign("None");
    }

    NamePool* const names = Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto text = names->Acquire(name);
    return text ? out.TryAssign(text.Value().View()) : Result<void>::Failure(text.Error());
}

// ---- 이름 ----

Text CurveInfoEdits::NameProblem(Name curve, StringView typed) const noexcept {
    const StringView text = typed.TrimAscii();
    NamePool* const names = Names();
    if (names == nullptr) {
        return Text(EditFailedText);
    }

    if (IsNoneName(text)) {
        return InvalidName(text);
    }

    if (!IsStorableName(allocator_, text)) {
        return UnstorableNameText();
    }

    // 없는 이름을 pool에 더하지 않고 찾는다.
    const auto name = names->TryFind(text);
    if (!name) {
        return name.Error() == ErrorCode::NotFound ? Text() : InvalidName(text);
    }

    return name.Value() != curve && args_.state->Find(name.Value()) != nullptr ? InvalidName(text)
                                                                               : Text();
}

Result<void> CurveInfoEdits::Add(StringView typed) noexcept {
    const StringView text = typed.TrimAscii();
    NamePool* const names = Names();
    if (names == nullptr || !NameProblem({}, text).IsEmpty()) {
        return NotifyFailed(AddTitle, ErrorCode::InvalidArgument);
    }

    const auto name = names->TryIntern(text);
    if (!name) {
        return NotifyFailed(AddTitle, name.Error());
    }

    // 고치는 동안의 알림이 이 편집을 놓을 수 있어 상태를 쥔다.
    const Name added = name.Value();
    const SharedPtr<CurveInfoState> state = args_.state;
    if (auto edited = Edit(AddTitle, CurveInfoWriter::CreateLambda(
                                         [added](Array<SkeletonCurveInfo>& curves) noexcept {
                                             SkeletonCurveInfo curve(curves.GetAllocator());
                                             curve.name = added;
                                             return curves.TryPushBack(Move(curve));
                                         }));
        !edited) {
        return edited;
    }

    return state->SelectOne(added);
}

Result<void> CurveInfoEdits::Rename(Name curve, StringView typed) noexcept {
    const StringView text = typed.TrimAscii();
    NamePool* const names = Names();
    const CurveInfoItem* const item =
        args_.document != nullptr ? args_.state->Find(curve) : nullptr;
    if (names == nullptr || item == nullptr) {
        return NotifyFailed(RenameTitle, ErrorCode::NotFound);
    }

    if (item->text.View() == text) {
        return Result<void>::Success();
    }

    if (!NameProblem(curve, text).IsEmpty()) {
        return NotifyFailed(RenameTitle, ErrorCode::InvalidArgument);
    }

    const auto name = names->TryIntern(text);
    Array<Name> selected(allocator_);
    auto kept =
        name ? selected.TryAppend(args_.state->Selected()) : Result<void>::Failure(name.Error());
    if (!kept) {
        return NotifyFailed(RenameTitle, kept.Error());
    }

    // 문서가 바뀌면 상태는 없어진 이름을 고른 것에서 뺀다.
    const Name renamed = name.Value();
    const bool picked = args_.state->IsSelected(curve);
    for (Name& known : selected) {
        known = known == curve ? renamed : known;
    }

    const SharedPtr<CurveInfoState> state = args_.state;
    auto edited =
        Edit(RenameTitle,
             CurveInfoWriter::CreateLambda(
                 [&curve, &renamed](Array<SkeletonCurveInfo>& curves) noexcept -> Result<void> {
                     SkeletonCurveInfo* const found = FindCurve(curves, curve);
                     if (found == nullptr) {
                         return Result<void>::Failure(ErrorCode::NotFound);
                     }

                     found->name = renamed;
                     return Result<void>::Success();
                 }));
    if (edited && picked) {
        state->Select(Move(selected));
    }

    return edited;
}

// ---- 고치기 ----

Result<void> CurveInfoEdits::Delete(Span<const Name> curves) noexcept {
    if (args_.document == nullptr) {
        return NotifyFailed(DeleteTitle, ErrorCode::NotReady);
    }

    bool changes = false;
    for (const Name curve : curves) {
        changes = changes || args_.state->Find(curve) != nullptr;
    }

    if (!changes) {
        return Result<void>::Success();
    }

    return Edit(DeleteTitle,
                CurveInfoWriter::CreateLambda([curves](Array<SkeletonCurveInfo>& written) noexcept {
                    for (usize index = 0; index < written.Size();) {
                        if (Contains(curves, written[index].name)) {
                            (void)written.TryRemoveAt(index);
                        } else {
                            ++index;
                        }
                    }

                    return Result<void>::Success();
                }));
}

Result<void> CurveInfoEdits::SetFlag(Name curve, CurveInfoFlag flag, bool set) noexcept {
    const bool isMorph = flag == CurveInfoFlag::MorphTarget;
    const StringView title = isMorph ? MorphFlagTitle : MaterialFlagTitle;
    const CurveInfoItem* const item =
        args_.document != nullptr ? args_.state->Find(curve) : nullptr;
    if (item == nullptr) {
        return NotifyFailed(title, ErrorCode::NotFound);
    }

    if ((isMorph ? item->info.isMorphTarget : item->info.isMaterial) == set) {
        return Result<void>::Success();
    }

    return Edit(title, CurveInfoWriter::CreateLambda(
                           [curve, isMorph,
                            set](Array<SkeletonCurveInfo>& curves) noexcept -> Result<void> {
                               SkeletonCurveInfo* const found = FindCurve(curves, curve);
                               if (found == nullptr) {
                                   return Result<void>::Failure(ErrorCode::NotFound);
                               }

                               (isMorph ? found->isMorphTarget : found->isMaterial) = set;
                               return Result<void>::Success();
                           }));
}

Result<void> CurveInfoEdits::SetMaxLod(Span<const Name> curves, uint8 lod) noexcept {
    if (args_.document == nullptr) {
        return NotifyFailed(LinksTitle, ErrorCode::NotReady);
    }

    bool changes = false;
    for (const Name curve : curves) {
        const CurveInfoItem* const item = args_.state->Find(curve);
        changes = changes || item == nullptr || item->info.maxLod != lod;
    }

    if (!changes) {
        return Result<void>::Success();
    }

    return Edit(LinksTitle,
                CurveInfoWriter::CreateLambda(
                    [curves, lod](Array<SkeletonCurveInfo>& written) noexcept -> Result<void> {
                        for (const Name curve : curves) {
                            SkeletonCurveInfo* const found = FindCurve(written, curve);
                            if (found == nullptr) {
                                return Result<void>::Failure(ErrorCode::NotFound);
                            }

                            found->maxLod = lod;
                        }

                        return Result<void>::Success();
                    }));
}

// ---- 연결 본 ----

Result<void> CurveInfoEdits::EditBones(Span<const Name> curves, const BoneWrite& write) noexcept {
    return Edit(LinksTitle,
                CurveInfoWriter::CreateLambda(
                    [curves, &write](Array<SkeletonCurveInfo>& written) noexcept -> Result<void> {
                        for (const Name curve : curves) {
                            SkeletonCurveInfo* const found = FindCurve(written, curve);
                            if (found == nullptr) {
                                return Result<void>::Failure(ErrorCode::NotFound);
                            }

                            if (auto changed = write.Execute(found->linkedBones); !changed) {
                                return changed;
                            }
                        }

                        return Result<void>::Success();
                    }));
}

Result<void> CurveInfoEdits::AddBone(Span<const Name> curves) noexcept {
    return EditBones(curves, BoneWrite::CreateLambda([](Array<Name>& bones) noexcept {
                         return bones.TryPushBack(Name());
                     }));
}

Result<void> CurveInfoEdits::ClearBones(Span<const Name> curves) noexcept {
    bool changes = false;
    for (const Name curve : curves) {
        const CurveInfoItem* const item =
            args_.document != nullptr ? args_.state->Find(curve) : nullptr;
        changes = changes || item == nullptr || !item->info.linkedBones.IsEmpty();
    }

    if (!changes) {
        return Result<void>::Success();
    }

    return EditBones(curves, BoneWrite::CreateLambda([](Array<Name>& bones) noexcept {
                         bones.Clear();
                         return Result<void>::Success();
                     }));
}

Result<void> CurveInfoEdits::InsertBone(Span<const Name> curves, uint32 index) noexcept {
    return EditBones(curves, BoneWrite::CreateLambda([index](Array<Name>& bones) noexcept {
                         return index < bones.Size()
                                    ? bones.TryInsert(Name(), index)
                                    : Result<void>::Failure(ErrorCode::InvalidArgument);
                     }));
}

Result<void> CurveInfoEdits::RemoveBone(Span<const Name> curves, uint32 index) noexcept {
    return EditBones(curves, BoneWrite::CreateLambda([index](Array<Name>& bones) noexcept {
                         return index < bones.Size()
                                    ? bones.TryRemoveAt(index)
                                    : Result<void>::Failure(ErrorCode::InvalidArgument);
                     }));
}

Result<void> CurveInfoEdits::DuplicateBone(Span<const Name> curves, uint32 index) noexcept {
    return EditBones(curves,
                     BoneWrite::CreateLambda([index](Array<Name>& bones) noexcept -> Result<void> {
                         if (index >= bones.Size()) {
                             return Result<void>::Failure(ErrorCode::InvalidArgument);
                         }

                         const Name bone = bones[index];
                         return bones.TryInsert(bone, index + 1);
                     }));
}

Result<void> CurveInfoEdits::SetBone(Span<const Name> curves, uint32 index, Name bone) noexcept {
    bool changes = false;
    for (const Name curve : curves) {
        const CurveInfoItem* const item =
            args_.document != nullptr ? args_.state->Find(curve) : nullptr;
        changes = changes || item == nullptr || index >= item->info.linkedBones.Size() ||
                  item->info.linkedBones[index] != bone;
    }

    if (!changes) {
        return Result<void>::Success();
    }

    return EditBones(
        curves, BoneWrite::CreateLambda([index, bone](Array<Name>& bones) noexcept -> Result<void> {
            if (index >= bones.Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            bones[index] = bone;
            return Result<void>::Success();
        }));
}

// ---- 클립보드 ----

bool CurveInfoEdits::CanCopy() const noexcept {
    return args_.document != nullptr && args_.platform.writeClipboardText != nullptr;
}

Result<void> CurveInfoEdits::Copy(Span<const Name> wanted) noexcept {
    NamePool* const names = Names();
    if (!CanCopy() || names == nullptr || wanted.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<SkeletonCurveInfo> curves(allocator_);
    Result<void> copied = Result<void>::Success();
    for (const CurveInfoItem& item : args_.state->Curves()) {
        if (!copied || !Contains(wanted, item.info.name)) {
            continue;
        }

        SkeletonCurveInfo curve(allocator_);
        copied = CopyCurveInfo(item.info, curve);
        if (copied) {
            copied = curves.TryPushBack(Move(curve));
        }
    }

    StringBuilder<512> text(allocator_);
    if (copied) {
        const Array<SkeletonCurveInfo>& written = curves;
        copied = WriteCurveInfoText(written.View(), *names, text);
    }

    if (copied) {
        copied = args_.platform.writeClipboardText(text.View());
    }

    if (!copied) {
        Log::Warning(LogEditorMesh, "The curves could not be copied: {Error}",
                     ErrorCodeName(copied.Error()));
        ShowMeshNotice(allocator_, args_.window, Text(CopyFailedText));
    }

    return copied;
}

bool CurveInfoEdits::CanPaste() const noexcept {
    if (args_.platform.readClipboardText == nullptr || !CanEdit()) {
        return false;
    }

    // 메뉴를 그릴 때마다 묻는 것이라 읽지 못해도 알리지 않는다. 실행할 때 알린다.
    String text(allocator_);
    return args_.platform.readClipboardText(text).IsOk() && IsCurveInfoText(text.View());
}

Result<void> CurveInfoEdits::Paste() noexcept {
    NamePool* const names = Names();
    if (names == nullptr || args_.platform.readClipboardText == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!CanEdit()) {
        return NotifyFailed(PasteTitle, ErrorCode::PermissionDenied);
    }

    String text(allocator_);
    if (auto read = args_.platform.readClipboardText(text); !read) {
        return NotifyFailed(PasteTitle, read.Error());
    }

    if (!IsCurveInfoText(text.View())) {
        return Result<void>::Success();
    }

    Array<SkeletonCurveInfo> pasted(allocator_);
    Array<Name> selected(allocator_);
    auto read = ReadCurveInfoText(text.View(), *names, pasted);
    for (const SkeletonCurveInfo& curve : pasted) {
        const Array<Name>& picked = selected;
        if (read && !Contains(picked.View(), curve.name)) {
            read = selected.TryPushBack(curve.name);
        }
    }

    if (!read) {
        return NotifyFailed(PasteTitle, read.Error());
    }

    if (pasted.IsEmpty()) {
        return Result<void>::Success();
    }

    const SharedPtr<CurveInfoState> state = args_.state;
    bool changes = false;
    for (const SkeletonCurveInfo& curve : pasted) {
        changes = changes || !KeepsValues(state->Find(curve.name), curve);
    }

    if (!changes) {
        // 이미 같은 값이면 실행 취소 기록 없이 고르기만 한다.
        state->Select(Move(selected));
        return Result<void>::Success();
    }

    const auto write = [&pasted](Array<SkeletonCurveInfo>& curves) noexcept -> Result<void> {
        for (const SkeletonCurveInfo& curve : pasted) {
            SkeletonCurveInfo* const known = FindCurve(curves, curve.name);
            SkeletonCurveInfo next(curves.GetAllocator());
            if (auto copied = CopyCurveInfo(curve, next); !copied) {
                return copied;
            }

            if (known != nullptr) {
                // 있는 이름은 대소문자까지 그대로 둔다.
                next.name = known->name;
                *known = Move(next);
            } else if (auto added = curves.TryPushBack(Move(next)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };
    auto edited = Edit(PasteTitle, CurveInfoWriter::CreateLambda(write));
    if (edited) {
        state->Select(Move(selected));
    }

    return edited;
}

} // namespace rocks::editor
