#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonEditing.h"
#include "SkeletonSheet.h"
#include "SkeletonState.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Documents/EditDocument.h>

// SkeletonEditing의 값 고치기다(Docs/Design/MeshEditor 17.8절). 명령은
// SkeletonEditing.cpp에 있다.
namespace rocks::editor {

namespace skeleton_editing_values_file {

namespace {

constexpr StringView AlwaysAnimatedField = "forceAlwaysAnimated";

bool IsSamePlace(const BoneSocket& left, const BoneSocket& right) noexcept {
    return left.relativeLocation == right.relativeLocation &&
           left.relativeRotation == right.relativeRotation &&
           left.relativeScale == right.relativeScale;
}

void CopyPlace(const BoneSocket& from, BoneSocket& to) noexcept {
    to.relativeLocation = from.relativeLocation;
    to.relativeRotation = from.relativeRotation;
    to.relativeScale = from.relativeScale;
}

} // namespace

} // namespace skeleton_editing_values_file

using namespace skeleton_editing_values_file;

Result<BoneSocket> SkeletonEditing::ReadSocket(const SkeletonItemRef& socket) const noexcept {
    if (args_.document == nullptr) {
        return Result<BoneSocket>::Failure(ErrorCode::NotReady);
    }

    SkeletonSheet sheet(allocator_);
    if (auto read = sheet.Read(*args_.document, args_.mesh); !read) {
        return Result<BoneSocket>::Failure(read.Error());
    }

    const BoneSocket* const found = sheet.Find(socket);
    return found != nullptr ? Result<BoneSocket>::Success(*found)
                            : Result<BoneSocket>::Failure(ErrorCode::NotFound);
}

Result<void> SkeletonEditing::CopyNameText(Name name, String& out) const noexcept {
    if (Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto text = Names()->Acquire(name);
    return text ? out.TryAssign(text.Value().View()) : Result<void>::Failure(text.Error());
}

Result<void> SkeletonEditing::ReadSockets(Span<const SkeletonItemRef> sockets,
                                          Array<BoneSocket>& out) const noexcept {
    out.Clear();
    if (args_.document == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    SkeletonSheet sheet(allocator_);
    if (auto read = sheet.Read(*args_.document, args_.mesh); !read) {
        return read;
    }

    const Optional<SkeletonSocketPreview>& preview = args_.state->Preview();
    for (const SkeletonItemRef& ref : sockets) {
        BoneSocket* const found = sheet.Find(ref);
        if (found == nullptr) {
            continue;
        }

        if (preview.HasValue() && preview.Value().socket == ref) {
            CopyPlace(preview.Value().value, *found);
        }

        if (auto added = out.TryPushBack(*found); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SkeletonEditing::EditValues(Span<const SkeletonItemRef> sockets, StringView field,
                                         const ValueEdit& apply) noexcept {
    auto title = TryFormat(allocator_, "Edit {}", field);
    if (!title) {
        return NotifyFailed(field, title.Error());
    }

    return Edit(title.Value().View(),
                SheetEdit::CreateLambda(
                    [sockets, &apply](SkeletonSheet& sheet, Array<SkeletonItemRef>&) noexcept {
                        for (const SkeletonItemRef& ref : sockets) {
                            BoneSocket* const found = sheet.Find(ref);
                            if (found != nullptr && apply.Execute(*found)) {
                                sheet.Side(ref.kind).changed = true;
                            }
                        }

                        return Result<void>::Success();
                    }));
}

Result<void> SkeletonEditing::SetComponent(Span<const SkeletonItemRef> sockets, SocketField field,
                                           uint32 component, double value) noexcept {
    return EditValues(
        sockets, SocketFieldName(field),
        ValueEdit::CreateLambda([field, component, value](BoneSocket& socket) noexcept {
            return SetSocketComponent(socket, field, component, value);
        }));
}

Result<void> SkeletonEditing::ResetField(Span<const SkeletonItemRef> sockets,
                                         SocketField field) noexcept {
    return EditValues(sockets, SocketFieldName(field),
                      ValueEdit::CreateLambda([field](BoneSocket& socket) noexcept {
                          const bool changed = !IsSocketFieldDefault(socket, field);
                          ResetSocketField(socket, field);
                          return changed;
                      }));
}

Result<void> SkeletonEditing::SetAlwaysAnimated(Span<const SkeletonItemRef> sockets,
                                                bool animated) noexcept {
    return EditValues(sockets, AlwaysAnimatedField,
                      ValueEdit::CreateLambda([animated](BoneSocket& socket) noexcept {
                          const bool changed = socket.forceAlwaysAnimated != animated;
                          socket.forceAlwaysAnimated = animated;
                          return changed;
                      }));
}

Result<void> SkeletonEditing::CommitPreview(StringView title) noexcept {
    // 쓰는 동안의 알림이 이 객체를 놓을 수 있으므로 상태를 쥔다.
    const SharedPtr<SkeletonState> state = args_.state;
    if (!state || !state->Preview().HasValue()) {
        return Result<void>::Success();
    }

    // 에셋을 쓰면 상태가 미리 보기를 버린다.
    const SkeletonSocketPreview preview = state->Preview().Value();
    auto edited = Edit(
        title, SheetEdit::CreateLambda(
                   [this, &preview](SkeletonSheet& sheet, Array<SkeletonItemRef>& select) noexcept {
                       BoneSocket* const found = sheet.Find(preview.socket);
                       if (found == nullptr) {
                           return Result<void>::Failure(ErrorCode::NotFound);
                       }

                       if (IsSamePlace(*found, preview.value)) {
                           return Result<void>::Success();
                       }

                       if (!preview.duplicate) {
                           CopyPlace(preview.value, *found);
                           sheet.Side(preview.socket.kind).changed = true;
                           return Result<void>::Success();
                       }

                       BoneSocket copy = *found;
                       CopyPlace(preview.value, copy);
                       const auto name = FreeName(sheet, copy.name);
                       if (!name) {
                           return Result<void>::Failure(name.Error());
                       }

                       copy.name = name.Value();
                       if (auto added = sheet.Add(preview.socket.kind, copy); !added) {
                           return added;
                       }

                       return select.TryPushBack({.kind = preview.socket.kind, .name = copy.name});
                   }));
    // 쓰지 않았거나 실패했으면 에셋의 자리로 되돌린다.
    state->EndPreview();
    return edited;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
