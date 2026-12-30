#include "ExchangeRigFormula.h"

#include <Core/Move.h>

namespace rocks::exchange_detail {

namespace exchange_rig_formula {

using Kind = ExchangeRigFormulaKind;

constexpr uint32 MaxDepth = 32;

bool IsWordLetter(char letter) noexcept {
    return (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') ||
           (letter >= '0' && letter <= '9') || letter == '_' || letter == '.';
}

class Reader {
public:
    Reader(StringView text, Array<ExchangeRigFormula>& out) noexcept : text_(text), out_(out) {
    }

    Result<uint32> Read(uint32 depth) noexcept {
        SkipSpaces();
        const char first = Peek();
        if (depth > MaxDepth || first == '\0') {
            return Malformed();
        }

        ExchangeRigFormula item;
        if (!IsWordLetter(first) || (first >= '0' && first <= '9')) {
            item.text = TakeLiteral();
            return item.text.IsEmpty() ? Malformed() : Add(item);
        }

        item.text = TakeWord();
        if (item.text == "true" || item.text == "false") {
            return Add(item);
        }

        const bool isNode = item.text.StartsWith("Rig.", StringComparison::CaseSensitive);
        if (!isNode && Peek() != '(') {
            item.kind = Kind::Path;
            return Add(item);
        }

        item.kind = isNode ? Kind::Node : Kind::Function;
        const auto made = Add(item);
        uint32 last = ExchangeRigNoFormula;
        auto done = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
        if (done && isNode && Peek() == '{') {
            done = ReadItems(made.Value(), '}', true, depth, last);
        }

        if (done) {
            done = Peek() == '(' ? ReadItems(made.Value(), ')', false, depth, last)
                                 : Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return done ? Result<uint32>::Success(uint32(made.Value()))
                    : Result<uint32>::Failure(done.Error());
    }

    bool IsAtEnd() noexcept {
        SkipSpaces();
        return place_ == text_.ByteCount();
    }

private:
    static Result<uint32> Malformed() noexcept {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    char Peek() const noexcept {
        return place_ < text_.ByteCount() ? text_.Data()[place_] : '\0';
    }

    void SkipSpaces() noexcept {
        while (Peek() == ' ' || Peek() == '\n' || Peek() == '\r') {
            ++place_;
        }
    }

    StringView TakeWord() noexcept {
        const usize first = place_;
        while (IsWordLetter(Peek())) {
            ++place_;
        }

        return text_.SliceBytes(first, place_ - first);
    }

    // JSON 값 하나의 끝까지다. 안의 문법은 쓸 때 JsonDocument가 본다.
    StringView TakeLiteral() noexcept {
        const usize first = place_;
        uint32 depth = 0;
        bool isInText = false;
        for (; place_ < text_.ByteCount(); ++place_) {
            const char letter = Peek();
            if (isInText) {
                isInText = letter != '"';
                continue;
            }

            if (letter == '"') {
                isInText = true;
            } else if (letter == '{' || letter == '[') {
                ++depth;
            } else if (depth == 0 && (letter == ',' || letter == ')' || letter == '}' ||
                                      letter == ' ' || letter == '\n')) {
                break;
            } else if (letter == '}' || letter == ']') {
                --depth;
            }
        }

        return text_.SliceBytes(first, place_ - first);
    }

    Result<uint32> Add(const ExchangeRigFormula& item) noexcept {
        const uint32 index = static_cast<uint32>(out_.Size());
        const auto added = out_.TryPushBack(item);
        return added ? Result<uint32>::Success(uint32(index))
                     : Result<uint32>::Failure(added.Error());
    }

    // 여는 글자부터 end까지의 인자나 속성을 owner의 아래에 잇는다. last는 owner의 마지막 아래다.
    Result<void> ReadItems(uint32 owner, char end, bool isProperty, uint32 depth,
                           uint32& last) noexcept {
        ++place_;
        SkipSpaces();
        while (Peek() != end) {
            // "이름: 식"이나 "이름=식"인지 앞서 본다.
            const usize start = place_;
            StringView name = TakeWord();
            bool isOptional = Peek() == '?';
            place_ += isOptional ? 1 : 0;
            SkipSpaces();
            if (!name.IsEmpty() && (Peek() == ':' || Peek() == '=')) {
                ++place_;
            } else {
                name = StringView();
                isOptional = false;
                place_ = start;
            }

            const auto item = Read(depth + 1);
            if (!item) {
                return Result<void>::Failure(item.Error());
            }

            out_[item.Value()].name = name;
            out_[item.Value()].isProperty = isProperty;
            out_[item.Value()].isOptional = isOptional;
            (last == ExchangeRigNoFormula ? out_[owner].first : out_[last].next) = item.Value();
            last = item.Value();
            SkipSpaces();
            if (Peek() == ',') {
                ++place_;
                SkipSpaces();
            } else if (Peek() != end) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        ++place_;
        return Result<void>::Success();
    }

    StringView text_;
    Array<ExchangeRigFormula>& out_;
    usize place_ = 0;
};

} // namespace exchange_rig_formula

Result<uint32> ReadExchangeRigFormula(StringView text, Array<ExchangeRigFormula>& out) noexcept {
    exchange_rig_formula::Reader reader(text, out);
    auto root = reader.Read(0);
    return root && !reader.IsAtEnd() ? Result<uint32>::Failure(ErrorCode::InvalidArgument)
                                     : Move(root);
}

} // namespace rocks::exchange_detail
