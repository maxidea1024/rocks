#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphQuestion.h"

#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_graph_question {

constexpr TextLiteral TitleText =
    Loc("AnimationGraphEditor.Question.Title", "Animation Graph Editor");

ui::AppMessageType TypeOf(AnimationGraphQuestionKind kind) noexcept {
    switch (kind) {
    case AnimationGraphQuestionKind::ApplyBeforeClose:
        return ui::AppMessageType::YesNoCancel;
    case AnimationGraphQuestionKind::DiscardErrors:
    case AnimationGraphQuestionKind::Confirm:
        return ui::AppMessageType::YesNo;
    case AnimationGraphQuestionKind::Failed:
        break;
    }

    return ui::AppMessageType::Ok;
}

} // namespace animation_graph_question

AnimationGraphQuestion::AnimationGraphQuestion(Allocator& allocator) noexcept
    : question_(allocator) {
}

Result<void> AnimationGraphQuestion::Open(const ui::Element& from,
                                          const SharedPtr<ui::TextShaper>& shaper,
                                          AnimationGraphQuestionKind kind, Text&& message,
                                          Answer&& answer) noexcept {
    const bool isFailure = kind == AnimationGraphQuestionKind::Failed;
    return question_.Open(
        from, shaper,
        {.category = isFailure ? ui::AppMessageCategory::Error : ui::AppMessageCategory::Warning,
         .type = animation_graph_question::TypeOf(kind),
         .title = Text(animation_graph_question::TitleText),
         .message = Move(message)},
        Move(answer));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
