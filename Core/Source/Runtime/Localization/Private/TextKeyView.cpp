#include "LocalizationInternal.h"

#include <Localization/CultureTag.h>
#include <Localization/TextKeyView.h>
#include <Platform/Fatal.h>

namespace rocks {

namespace detail {

// 키 보기의 노드 걷기다(Text의 friend — 노드를 공유한 Text를 만든다).
class TextKeyCollector {
public:
    TextKeyCollector(Array<Text>& out, usize maxParts) noexcept
        : out_(out), maxParts_(maxParts), visited_(out.GetAllocator()) {
    }

    // text의 부분을 모은다. 참이면 잘렸다.
    Result<bool> Run(const Text& text) noexcept {
        if (text.node_ == nullptr) {
            return Result<bool>::Success(false);
        }

        auto visited = Visit(text.node_, 1);
        if (!visited) {
            return Result<bool>::Failure(visited.Error());
        }

        return Result<bool>::Success(truncated_);
    }

    // part가 번역 대상 노드(Localized)인지다.
    static bool IsKeyPart(const Text& part) noexcept {
        return part.node_ != nullptr && part.node_->kind == TextKind::Localized;
    }

    // 번역 대상 부분의 정체다(IsKeyPart가 참인 part만). 게시된 노드는 불변이라 잠그지 않는다.
    static TextKeyPartIdentity Identity(const Text& part) noexcept {
        const TextNode& node = *part.node_;
        TextKeyPartIdentity identity;
        identity.id = node.id;
        identity.key = node.codeLiteral ? node.key.View() : StringView();
        // 패턴 표지가 없는 Localized가 메타데이터 문구다(Text::Metadata — 6.2절).
        identity.metadata = !node.patternSyntax;
        return identity;
    }

private:
    Result<void> Visit(TextNode* node, uint32 depth) noexcept {
        if (truncated_) {
            return Result<void>::Success();
        }

        if (depth > limits_.maxDepth) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        switch (node->kind) {
        case TextKind::Localized: {
            auto seen = Seen(node);
            if (!seen) {
                return Result<void>::Failure(seen.Error());
            }

            if (seen.Value()) {
                return Result<void>::Success();
            }

            return Add(node);
        }
        case TextKind::Format:
        case TextKind::CaseMap: {
            auto seen = Seen(node);
            if (!seen) {
                return Result<void>::Failure(seen.Error());
            }

            if (seen.Value()) {
                return Result<void>::Success();
            }

            if (auto remembered = Remember(node); !remembered) {
                return remembered;
            }

            if (auto pattern = Visit(node->pattern, depth + 1); !pattern) {
                return pattern;
            }

            for (const TextArgumentData& argument : node->arguments) {
                if (argument.value == nullptr) {
                    continue;
                }

                if (auto value = Visit(argument.value, depth + 1); !value) {
                    return value;
                }
            }

            return Result<void>::Success();
        }
        case TextKind::Invariant:
        case TextKind::Integer:
        case TextKind::Number:
        case TextKind::DateTime:
        case TextKind::Duration:
        case TextKind::Currency:
            return Result<void>::Success();
        }

        platform::Fatal("CollectTextKeyParts met an unknown text node kind");
    }

    // 이 호출에서 이미 걸은 노드면 참이다. 방문 하나와 비교마다 작업량 1이다.
    Result<bool> Seen(const TextNode* node) noexcept {
        const uint64 cost = uint64(visited_.Size()) + 1;
        if (cost > limits_.maxWork - work_) {
            return Result<bool>::Failure(ErrorCode::CapacityExceeded);
        }

        work_ += cost;
        for (const TextNode* visited : visited_) {
            if (visited == node) {
                return Result<bool>::Success(true);
            }
        }

        return Result<bool>::Success(false);
    }

    Result<void> Remember(const TextNode* node) noexcept {
        return visited_.TryPushBack(node);
    }

    // 새 번역 대상 노드를 out에 넣는다(상한이면 잘림만 표시한다).
    Result<void> Add(TextNode* node) noexcept {
        if (out_.Size() - first_ >= maxParts_) {
            truncated_ = true;
            return Result<void>::Success();
        }

        if (auto reserved = visited_.TryReserve(visited_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto reserved = out_.TryReserve(out_.Size() + 1); !reserved) {
            return reserved;
        }

        if (!RetainText(node)) {
            platform::Fatal("Text reference count overflow");
        }

        // 자리를 잡아 두었으므로 실패하지 않는다.
        (void)visited_.TryPushBack(node);
        (void)out_.TryPushBack(Text(node));
        return Result<void>::Success();
    }

    const TextResolveLimits limits_{};
    Array<Text>& out_;
    usize maxParts_;
    usize first_ = out_.Size();
    Array<const TextNode*> visited_;
    uint64 work_ = 0;
    bool truncated_ = false;
};

} // namespace detail

namespace {

// 상태 이름이다(TextKeyState 순).
constexpr StringView TextKeyStateNames[] = {
    "source", "pseudo", "translated", "unaccepted", "stale", "missing", "invalid",
};

static_assert(sizeof(TextKeyStateNames) / sizeof(TextKeyStateNames[0]) ==
                  static_cast<usize>(TextKeyState::Invalid) + 1,
              "every text key state has a name");

// context의 언어가 원문 언어(그 변형 포함)인지다. 문맥 태그는 Create가 정규화해 쥔 것이다.
bool IsSourceLanguageContext(const TextContextSnapshot& context) noexcept {
    auto tag = CultureTag::Parse(context.Culture());
    if (!tag) {
        platform::Fatal("A text context holds a culture tag that does not parse");
    }

    return tag.Value().Language() == SourceTextCulture;
}

} // namespace

StringView TextKeyStateName(TextKeyState state) noexcept {
    const usize index = static_cast<usize>(state);
    if (index >= sizeof(TextKeyStateNames) / sizeof(TextKeyStateNames[0])) {
        platform::Fatal("TextKeyStateName got a state outside the enumeration");
    }

    return TextKeyStateNames[index];
}

Result<bool> CollectTextKeyParts(const Text& text, Array<Text>& out, usize maxParts) noexcept {
    if (maxParts == 0) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    detail::TextKeyCollector collector(out, maxParts);
    return collector.Run(text);
}

Result<void> ReadTextKeyPart(const Text& part, TextKeyPartIdentity& out) noexcept {
    if (!detail::TextKeyCollector::IsKeyPart(part)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = detail::TextKeyCollector::Identity(part);
    return Result<void>::Success();
}

Result<TextKeyState> DescribeTextKeyPart(const Text& part,
                                         const TextContextSnapshot& context) noexcept {
    if (!detail::TextKeyCollector::IsKeyPart(part)) {
        return Result<TextKeyState>::Failure(ErrorCode::InvalidArgument);
    }

    if (!context.IsValid()) {
        return Result<TextKeyState>::Failure(ErrorCode::InvalidArgument);
    }

    if (context.IsPseudo()) {
        return Result<TextKeyState>::Success(TextKeyState::Pseudo);
    }

    if (context.Chain().IsEmpty()) {
        return Result<TextKeyState>::Success(TextKeyState::Source);
    }

    auto resolved = ResolveText(part, context);
    if (!resolved) {
        return Result<TextKeyState>::Failure(resolved.Error());
    }

    const TextResolveDiagnostics& diagnostics = resolved.Value().diagnostics;
    if (diagnostics.missingTranslations != 0) {
        return Result<TextKeyState>::Success(
            IsSourceLanguageContext(context) ? TextKeyState::Source : TextKeyState::Missing);
    }

    if (diagnostics.staleTranslations != 0) {
        return Result<TextKeyState>::Success(TextKeyState::Stale);
    }

    if (diagnostics.invalidTranslations != 0) {
        return Result<TextKeyState>::Success(TextKeyState::Invalid);
    }

    if (diagnostics.unacceptedTranslations != 0) {
        return Result<TextKeyState>::Success(TextKeyState::Unaccepted);
    }

    return Result<TextKeyState>::Success(TextKeyState::Translated);
}

} // namespace rocks
