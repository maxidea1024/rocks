#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// AudioInspectorValueTable의 한 줄이다. 칸은 글자(사용자의 이름), 이름표(화면의 문구), 값 가운데
// 하나이고, 값의 글자는 테이블의 format이 만든다. 비워 둔 칸은 빈 칸이다.
class AudioInspectorValueRow final {
public:
    struct Cell {
        explicit Cell(Allocator& allocator) noexcept : text(allocator) {
        }

        // 찾기와 정렬이 보는 글자다. 이름표는 언어와 상관없이 원문이다.
        StringView Searchable() const noexcept {
            return label ? label->Source() : text.View();
        }

        String text;
        Optional<TextLiteral> label;
        Optional<int64> value;
    };

    explicit AudioInspectorValueRow(Allocator& allocator) noexcept
        : allocator_(allocator), cells_(allocator) {
    }

    // 칸을 모두 비우고 새 줄로 쓴다. 오류: 할당 실패.
    Result<void> Reset(uint64 key, AssetId asset, usize columns) noexcept {
        key_ = key;
        asset_ = asset;
        for (Cell& cell : cells_) {
            Empty(cell);
        }

        while (cells_.Size() < columns) {
            if (auto added = cells_.TryPushBack(Cell(allocator_)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 메모리가 모자라면 빈 칸으로 남는다.
    void SetText(usize column, StringView text) noexcept {
        Empty(cells_[column]);
        if (!cells_[column].text.TryAssign(text)) {
            cells_[column].text.Clear();
        }
    }

    void SetLabel(usize column, TextLiteral label) noexcept {
        Empty(cells_[column]);
        cells_[column].label = label;
    }

    // 정렬도 이 값으로 한다. 같은 열의 같은 값은 글자도 같아야 한다.
    void SetValue(usize column, int64 value) noexcept {
        Empty(cells_[column]);
        cells_[column].value = value;
    }

    uint64 Key() const noexcept {
        return key_;
    }

    AssetId Asset() const noexcept {
        return asset_;
    }

    const Cell& At(usize column) const noexcept {
        return cells_[column];
    }

private:
    static void Empty(Cell& cell) noexcept {
        cell.text.Clear();
        cell.label.Reset();
        cell.value.Reset();
    }

    Allocator& allocator_;
    uint64 key_ = 0;
    AssetId asset_{};
    Array<Cell> cells_;
};

} // namespace rocks::editor
