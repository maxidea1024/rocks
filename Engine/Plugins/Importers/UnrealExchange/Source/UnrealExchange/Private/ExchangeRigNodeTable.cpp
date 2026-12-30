#include "ExchangeRigNodeTable.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>

namespace rocks::exchange_detail {

namespace exchange_rig_node_table {

using Kind = ExchangeRigTableLineKind;

constexpr usize SpacesPerLevel = 2;

Result<void> Malformed() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// text의 첫 줄을 line에 떼어 낸다. 남은 것이 없으면 거짓이다.
bool TakeLine(StringView& text, StringView& line) noexcept {
    if (text.IsEmpty()) {
        return false;
    }

    StringView after;
    if (!text.Split("\n", line, after)) {
        line = text;
        after = StringView();
    }

    text = after;
    line = line.TrimAsciiEnd();
    return true;
}

// text의 첫 낱말을 떼어 낸다. 앞뒤의 공백은 버린다.
StringView TakeWord(StringView& text) noexcept {
    text = text.TrimAscii();
    StringView word;
    StringView after;
    if (!text.Split(" ", word, after)) {
        word = text;
        after = StringView();
    }

    text = after.TrimAscii();
    return word;
}

usize CountSpaces(StringView line) noexcept {
    return line.ByteCount() - line.TrimAsciiStart().ByteCount();
}

// 이름 앞의 "RigUnit_" 같은 접두어의 길이다.
usize PrefixSize(StringView type) noexcept {
    for (usize index = 0; index < type.ByteCount(); ++index) {
        if (type.Data()[index] == '_') {
            return index + 1;
        }
    }

    return 0;
}

int32 Compare(StringView leftName, StringView leftPrefix, StringView rightName,
              StringView rightPrefix) noexcept {
    const int32 name = StringView::CompareBytes(leftName, rightName);
    return name != 0 ? name : StringView::CompareBytes(leftPrefix, rightPrefix);
}

bool ReadStatement(StringView text, ExchangeRigTableLine& out) noexcept {
    StringView left;
    StringView right;
    if (text.Split(" -> ", left, right)) {
        out.kind = Kind::Give;
        out.name = left.TrimAscii();
        out.text = right.TrimAscii();
        return !out.name.IsEmpty() && !out.text.IsEmpty();
    }

    if (text.StartsWith("Rig.", StringComparison::CaseSensitive)) {
        out.kind = Kind::Make;
        out.text = text;
        return true;
    }

    if (text.Split(" = ", left, right)) {
        out.kind = Kind::Make;
        out.name = left.TrimAscii();
        out.text = right.TrimAscii();
        return !out.name.IsEmpty() && !out.name.Contains(" ") &&
               out.text.StartsWith("Rig.", StringComparison::CaseSensitive);
    }

    StringView rest = text;
    const StringView word = TakeWord(rest);
    if (word == "skip") {
        out.kind = Kind::Skip;
        return rest.IsEmpty();
    }

    if (word == "differs" || word == "none") {
        out.kind = word == "differs" ? Kind::Differs : Kind::None;
        out.text = rest;
        return !rest.IsEmpty();
    }

    if (word == "when") {
        out.kind = Kind::When;
        const bool isWhole = rest.Split(" is ", left, right);
        out.name = left.TrimAscii();
        out.text = right.TrimAscii();
        return isWhole && !out.name.IsEmpty() && !out.text.IsEmpty();
    }

    out.name = TakeWord(rest);
    if (word == "each") {
        out.kind = Kind::Each;
        return !out.name.IsEmpty() && rest.IsEmpty();
    }

    if (word != "drop") {
        return false;
    }

    out.kind = Kind::Drop;
    if (rest.IsEmpty()) {
        return !out.name.IsEmpty();
    }

    const StringView joint = TakeWord(rest);
    out.text = rest;
    return !rest.IsEmpty() && joint == "unless";
}

// 식이 다음 줄로 이어지는지다.
bool IsContinued(StringView line) noexcept {
    return line.EndsWith(",") || line.EndsWith("(") || line.EndsWith("{");
}

} // namespace exchange_rig_node_table

Result<void> ExchangeRigNodeTable::Add(const ExchangeRigTableText& table) noexcept {
    using namespace exchange_rig_node_table;

    StringView rest = table.text;
    StringView line;
    // 지금 줄의 자리와, 이름만 읽고 아직 내용을 모르는 블록의 수다.
    const char* const end = table.text.Data() + table.text.ByteCount();
    usize open = blocks_.Size();
    bool hasLines = false;
    const auto close = [&](const char* place) noexcept {
        for (usize index = open; index < blocks_.Size(); ++index) {
            const char* const first = blocks_[index].text.Data();
            blocks_[index].text = StringView(first, static_cast<usize>(place - first));
        }

        open = blocks_.Size();
    };
    while (!rest.IsEmpty()) {
        const char* const place = rest.Data();
        (void)TakeLine(rest, line);
        if (line.IsEmpty() || line.StartsWith("#")) {
            continue;
        }

        if (CountSpaces(line) > 0) {
            hasLines = true;
            continue;
        }

        // 이름만 있는 줄이 이어지면 한 블록의 이름들이다.
        if (hasLines) {
            close(place);
            hasLines = false;
        }

        const char* const first = rest.IsEmpty() ? end : rest.Data();
        while (!line.IsEmpty()) {
            Block block;
            block.prefix = table.prefix;
            block.name = TakeWord(line);
            block.text = StringView(first, 0);
            if (auto added = blocks_.TryPushBack(block); !added) {
                return added;
            }
        }

        for (usize index = open; index < blocks_.Size(); ++index) {
            blocks_[index].text = StringView(first, 0);
        }
    }

    if (!hasLines && open < blocks_.Size()) {
        return Malformed();
    }

    close(end);
    algo::Sort(blocks_.View(), [](const Block& left, const Block& right) noexcept {
        return Compare(left.name, left.prefix, right.name, right.prefix) < 0;
    });
    for (usize index = 1; index < blocks_.Size(); ++index) {
        const Block& left = blocks_[index - 1];
        const Block& right = blocks_[index];
        if (Compare(left.name, left.prefix, right.name, right.prefix) == 0) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return Result<void>::Success();
}

StringView ExchangeRigNodeTable::Find(StringView type) const noexcept {
    using namespace exchange_rig_node_table;

    const usize size = PrefixSize(type);
    const StringView prefix = type.SliceBytes(0, size);
    const StringView name = type.SliceBytes(size, type.ByteCount() - size);
    usize low = 0;
    usize high = blocks_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const Block& block = blocks_[middle];
        const int32 order = Compare(block.name, block.prefix, name, prefix);
        if (order == 0) {
            return block.text;
        }

        low = order < 0 ? middle + 1 : low;
        high = order < 0 ? high : middle;
    }

    return StringView();
}

Result<void> ExchangeRigNodeTable::Read(StringView block,
                                        Array<ExchangeRigTableLine>& out) noexcept {
    using namespace exchange_rig_node_table;

    StringView line;
    // 다음 줄이 가질 수 있는 가장 깊은 단계다.
    uint32 deepest = 0;
    while (TakeLine(block, line)) {
        StringView text = line.TrimAsciiStart();
        if (text.IsEmpty() || text.StartsWith("#")) {
            continue;
        }

        const usize spaces = CountSpaces(line);
        while (IsContinued(line) && TakeLine(block, line)) {
            const char* const end = line.Data() + line.ByteCount();
            text = StringView(text.Data(), static_cast<usize>(end - text.Data()));
        }

        ExchangeRigTableLine read;
        read.level = static_cast<uint32>(spaces / SpacesPerLevel) - 1;
        if (spaces < SpacesPerLevel || spaces % SpacesPerLevel != 0 || read.level > deepest ||
            !ReadStatement(text, read)) {
            return Malformed();
        }

        const bool isOpening = read.kind == Kind::When || read.kind == Kind::Each;
        deepest = read.level + (isOpening ? 1 : 0);
        if (auto added = out.TryPushBack(read); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
