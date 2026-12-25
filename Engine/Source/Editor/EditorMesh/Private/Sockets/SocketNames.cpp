#include "SocketNames.h"

#include "../NoneName.h"

#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace socket_names_file {

namespace {

// UE SSocketManager.cpp와 SkeletonTreeSocketItem.cpp의 글이다.
constexpr TextLiteral NameEmptyText =
    Loc("MeshEditor.Sockets.NameEmpty", "Sockets must have a name!");
constexpr TextLiteral NameUsedText = Loc("MeshEditor.Sockets.NameUsed", "Socket name in use!");
constexpr TextLiteral EditFailedText =
    Loc("MeshEditor.Sockets.EditFailed", "The sockets could not be changed.");
constexpr TextLiteral CopyFailedText =
    Loc("MeshEditor.Sockets.CopyFailed", "The selected sockets could not be copied.");

} // namespace

} // namespace socket_names_file

using namespace socket_names_file;

Text SocketEditFailedText() noexcept {
    return Text(EditFailedText);
}

Text SocketCopyFailedText() noexcept {
    return Text(CopyFailedText);
}

Result<Name> FindFreeSocketName(Allocator& allocator, NamePool& names, StringView base,
                                StringView separator, bool tryBase, usize usedCount,
                                const SocketNameUsed& used) noexcept {
    if (tryBase) {
        // 번호를 뗀 밑이름이 "None"이면 그대로는 빈 이름이다. 번호를 붙이면 쓸 수 있다.
        auto name = names.TryIntern(base);
        if (!name || (!name.Value().IsNone() && !used.Execute(name.Value()))) {
            return name;
        }
    }

    // 쓰는 이름은 usedCount개까지이므로 그보다 하나 많이 보면 반드시 찾는다.
    for (usize number = 0; number <= usedCount; ++number) {
        auto text = TryFormat(allocator, "{}{}{}", base, separator, number);
        if (!text) {
            return Result<Name>::Failure(text.Error());
        }

        auto name = names.TryIntern(text.Value().View());
        if (!name || !used.Execute(name.Value())) {
            return name;
        }
    }

    return Result<Name>::Failure(ErrorCode::AlreadyExists);
}

bool ValidateSocketName(Allocator& allocator, NamePool* names, StringView text,
                        const SocketNameUsed& used, Text& error) noexcept {
    const StringView name = text.TrimAscii();
    if (name.IsEmpty()) {
        error = Text(NameEmptyText);
        return false;
    }

    if (IsNoneName(name)) {
        error = NoneNameText(name);
        return false;
    }

    if (!IsStorableName(allocator, name)) {
        error = UnstorableNameText();
        return false;
    }

    // 풀에 없는 글이면 쓰는 소켓도 없다.
    const Result<Name> known =
        names != nullptr ? names->TryFind(name) : Result<Name>::Failure(ErrorCode::NotReady);
    if (known && used.Execute(known.Value())) {
        error = Text(NameUsedText);
        return false;
    }

    return true;
}

} // namespace rocks::editor
