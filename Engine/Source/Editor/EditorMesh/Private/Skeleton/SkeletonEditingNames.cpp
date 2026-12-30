#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../MeshNotice.h"
#include "../NoneName.h"
#include "../Sockets/SocketNames.h"
#include "SkeletonEditing.h"
#include "SkeletonSheet.h"
#include "SkeletonState.h"
#include "SkeletonVirtualBones.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>

// SkeletonEditing의 이름 바꾸기와 지우기, 가상 본 더하기다(Docs/Design/MeshEditor 17.7·17.9절).
namespace rocks::editor {

namespace skeleton_editing_names_file {

namespace {

constexpr StringView NumberSeparator = "_";

// UE SkeletonTreeVirtualBoneItem.cpp의 글이다.
constexpr TextLiteral NameEmptyText =
    Loc("SkeletonTree.VirtualBone.NameEmpty", "Virtual bones must have a name!");
constexpr TextLiteral NameUsedText = Loc("SkeletonTree.VirtualBone.NameUsed", "Name in use!");
constexpr TextLiteral PairExistsText = Loc("SkeletonTree.VirtualBone.PairExists",
                                           "A virtual bone between these bones already exists.");
constexpr TextLiteral PairRepeatedText = Loc("SkeletonTree.VirtualBone.PairRepeated",
                                             "Another virtual bone would connect the same bones.");

} // namespace

} // namespace skeleton_editing_names_file

using namespace skeleton_editing_names_file;

// ---- 이름 바꾸기 ----

Optional<SkeletonItemRef> SkeletonEditing::RenameTarget() const noexcept {
    if (!args_.state) {
        return {};
    }

    const Span<const SkeletonItemRef> items = args_.state->Selection().Items();
    return items.Size() == 1 && items[0].IsRenamable() && CanEdit(items[0].kind)
               ? Optional<SkeletonItemRef>(items[0])
               : Optional<SkeletonItemRef>();
}

bool SkeletonEditing::ValidateName(const SkeletonItemRef& item, StringView text,
                                   Text& error) const noexcept {
    if (item.kind == SkeletonItemKind::VirtualBone) {
        return ValidateVirtualBoneName(item, text, error);
    }

    const auto used = SocketNameUsed::CreateLambda([this, &item](Name name) noexcept {
        const SkeletonItemRef other{.kind = item.kind, .name = name};
        return other != item && args_.state->Model().Find(other) != NoSkeletonItem;
    });
    return ValidateSocketName(allocator_, Names(), text, used, error);
}

bool SkeletonEditing::ValidateVirtualBoneName(const SkeletonItemRef& bone, StringView text,
                                              Text& error) const noexcept {
    const StringView rest = text.TrimAscii();
    if (rest.IsEmpty()) {
        error = Text(NameEmptyText);
        return false;
    }

    // 풀에 없는 글이면 쓰는 본도 없다. 글을 잇지 못하면 바꿀 때 알린다.
    const auto full = TryFormat(allocator_, "{}{}", VirtualBonePrefix, rest);
    if (full && !IsStorableName(allocator_, full.Value().View())) {
        error = UnstorableNameText();
        return false;
    }

    const Result<Name> known = full && Names() != nullptr
                                   ? Names()->TryFind(full.Value().View())
                                   : Result<Name>::Failure(ErrorCode::NotReady);
    if (!known || known.Value() == bone.name) {
        return true;
    }

    const SkeletonModel& model = args_.state->Model();
    for (const SkeletonItemKind kind : {SkeletonItemKind::Bone, SkeletonItemKind::VirtualBone}) {
        if (model.Find({.kind = kind, .name = known.Value()}) != NoSkeletonItem) {
            error = Text(NameUsedText);
            return false;
        }
    }

    return true;
}

Result<void> SkeletonEditing::SelectRenamed(const SkeletonItemRef& from,
                                            const SkeletonItemRef& next, bool pick,
                                            Array<SkeletonItemRef>& select) const noexcept {
    if (pick) {
        return select.TryPushBack(next);
    }

    const SkeletonSelection& picked = args_.state->Selection();
    if (!picked.IsSelected(from)) {
        return Result<void>::Success();
    }

    for (const SkeletonItemRef& item : picked.Items()) {
        if (auto added = select.TryPushBack(item == from ? next : item); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SkeletonEditing::Rename(const SkeletonItemRef& item, StringView text,
                                     bool pick) noexcept {
    NamePool* const names = Names();
    Text error;
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!item.IsRenamable() || args_.state->Model().Find(item) == NoSkeletonItem ||
        !ValidateName(item, text, error)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (item.kind == SkeletonItemKind::VirtualBone) {
        return RenameVirtualBone(item, text, pick);
    }

    constexpr StringView Title = "Rename Socket";
    const auto renamed = names->TryIntern(text.TrimAscii());
    if (!renamed) {
        return NotifyFailed(Title, renamed.Error());
    }

    const SkeletonItemRef next{.kind = item.kind, .name = renamed.Value()};
    return Edit(Title, SheetEdit::CreateLambda(
                           [this, &item, pick, &next](SkeletonSheet& sheet,
                                                      Array<SkeletonItemRef>& select) noexcept {
                               BoneSocket* const found = sheet.Find(item);
                               if (found == nullptr) {
                                   return Result<void>::Failure(ErrorCode::NotFound);
                               }

                               // 대소문자만 바꾼 이름은 같은 이름이지만 보이는 글이 다르다.
                               if (found->name.displayId != next.name.displayId) {
                                   found->name = next.name;
                                   sheet.Side(item.kind).changed = true;
                               }

                               return SelectRenamed(item, next, pick, select);
                           }));
}

Result<void> SkeletonEditing::RenameVirtualBone(const SkeletonItemRef& bone, StringView text,
                                                bool pick) noexcept {
    constexpr StringView Title = "Rename Virtual Bone in Skeleton";
    const auto full = TryFormat(allocator_, "{}{}", VirtualBonePrefix, text.TrimAscii());
    const Result<Name> renamed =
        full ? Names()->TryIntern(full.Value().View()) : Result<Name>::Failure(full.Error());
    if (!renamed) {
        return NotifyFailed(Title, renamed.Error(), Subject::VirtualBones);
    }

    const SkeletonItemRef next{.kind = SkeletonItemKind::VirtualBone, .name = renamed.Value()};
    return Edit(
        Title,
        SheetEdit::CreateLambda([this, &bone, pick, &next](
                                    SkeletonSheet& sheet, Array<SkeletonItemRef>& select) noexcept {
            const VirtualBone* const found = FindVirtualBone(sheet.VirtualBones(), bone.name);
            if (found == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            if (found->name.displayId != next.name.displayId) {
                sheet.RenameVirtualBone(bone.name, next.name);
            }

            return SelectRenamed(bone, next, pick, select);
        }),
        Subject::VirtualBones);
}

// ---- 지우기 ----

Result<void> SkeletonEditing::DeleteSelected() noexcept {
    if (!CanDelete()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize sockets = 0;
    usize bones = 0;
    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
        sockets += ref.IsSocket() ? 1 : 0;
        bones += ref.kind == SkeletonItemKind::VirtualBone ? 1 : 0;
    }

    const StringView title = bones == 0     ? "Delete Sockets"
                             : sockets == 0 ? "Remove Virtual Bone from Skeleton"
                                            : "Delete Sockets and Virtual Bones";
    bool repeated = false;
    auto deleted = EditSheet(
        title, SheetEdit::CreateLambda([this, bones, &repeated](SkeletonSheet& sheet,
                                                                Array<SkeletonItemRef>&) noexcept {
            // 지운 것은 상태가 고른 것에서 뺀다.
            for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
                if (ref.IsSocket()) {
                    (void)sheet.Remove(ref);
                } else if (ref.kind == SkeletonItemKind::VirtualBone) {
                    (void)sheet.RemoveVirtualBone(ref.name);
                }
            }

            repeated = bones != 0 && HasRepeatedVirtualBone(sheet.VirtualBones());
            return repeated ? Result<void>::Failure(ErrorCode::AlreadyExists)
                            : Result<void>::Success();
        }));
    if (deleted) {
        return deleted;
    }

    return repeated ? NotifyFailed(title, deleted.Error(), Text(PairRepeatedText))
                    : NotifyFailed(title, deleted.Error(),
                                   bones != 0 ? Subject::VirtualBones : Subject::Sockets);
}

// ---- 가상 본 더하기 ----

bool SkeletonEditing::CanAddVirtualBones() const noexcept {
    if (!args_.state || !CanEdit(SkeletonItemKind::VirtualBone)) {
        return false;
    }

    bool any = false;
    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
        if (!ref.IsSocket()) {
            any = true;
            // 스켈레톤에 없는 본은 가상 본의 소스가 될 수 없다.
            if (!CanHold(SkeletonItemKind::SkeletonSocket, ref)) {
                return false;
            }
        }
    }

    return any;
}

Result<Name> SkeletonEditing::FreeVirtualBoneName(const SkeletonSheet& sheet, Name source,
                                                  Name target) const noexcept {
    const auto from = Names()->Acquire(source);
    const auto to = Names()->Acquire(target);
    if (!from || !to) {
        return Result<Name>::Failure(!from ? from.Error() : to.Error());
    }

    const auto base =
        TryFormat(allocator_, "{}{}_{}", VirtualBonePrefix, from.Value().View(), to.Value().View());
    if (!base) {
        return Result<Name>::Failure(base.Error());
    }

    const SkeletonModel& model = args_.state->Model();
    const auto used = SocketNameUsed::CreateLambda([&model, &sheet](Name name) noexcept {
        return model.Find({.kind = SkeletonItemKind::Bone, .name = name}) != NoSkeletonItem ||
               FindVirtualBone(sheet.VirtualBones(), name) != nullptr;
    });
    return FindFreeSocketName(allocator_, *Names(), base.Value().View(), NumberSeparator, true,
                              model.Items().Size() + sheet.VirtualBones().Size(), used);
}

Result<void> SkeletonEditing::AddVirtualBones(Name target) noexcept {
    if (!CanAddVirtualBones() ||
        !CanHold(SkeletonItemKind::SkeletonSocket,
                 SkeletonItemRef{.kind = SkeletonItemKind::Bone, .name = target})) {
        // 고르개를 연 뒤 스켈레톤이나 고른 것이 바뀌었다.
        return NotifyFailed("Add Virtual Bone to Skeleton", ErrorCode::InvalidArgument,
                            Subject::VirtualBones);
    }

    bool skipped = false;
    auto added = Edit(
        "Add Virtual Bone to Skeleton",
        SheetEdit::CreateLambda([this, &target, &skipped](SkeletonSheet& sheet,
                                                          Array<SkeletonItemRef>& select) noexcept {
            for (const SkeletonItemRef& source : args_.state->Selection().Items()) {
                if (source.IsSocket()) {
                    continue;
                }

                if (HasVirtualBone(sheet.VirtualBones(), source.name, target)) {
                    skipped = true;
                    continue;
                }

                const auto name = FreeVirtualBoneName(sheet, source.name, target);
                if (!name) {
                    return Result<void>::Failure(name.Error());
                }

                VirtualBone bone;
                bone.sourceBone = source.name;
                bone.targetBone = target;
                bone.name = name.Value();
                if (auto kept = sheet.AddVirtualBone(bone); !kept) {
                    return kept;
                }

                if (auto kept = select.TryPushBack(
                        {.kind = SkeletonItemKind::VirtualBone, .name = bone.name});
                    !kept) {
                    return kept;
                }
            }

            return Result<void>::Success();
        }),
        Subject::VirtualBones);
    if (added && skipped) {
        ShowMeshInfo(allocator_, args_.window, Text(PairExistsText), false);
    }

    return added;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
