#include <UiConversationSampleTools/ConversationSampleAssets.h>

#include <Object/ObjectRegistry.h>
#include <UiConversationSample/ChatLineViewModel.generated.h>
#include <UiConversationSample/ChatScreen.generated.h>
#include <UiConversationSample/ConversationChoiceEntry.generated.h>
#include <UiConversationSample/ConversationChoiceViewModel.generated.h>
#include <UiConversationSample/ConversationKeyDecorator.generated.h>
#include <UiConversationSample/ConversationSampleNames.h>
#include <UiConversationSample/ConversationScript.generated.h>
#include <UiConversationSample/DialogueScreen.generated.h>
#include <UiSampleContent/WidgetAssetBuilder.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Layout/HorizontalBoxWidget.generated.h>
#include <UiWidget/Layout/SizeBoxWidget.generated.h>
#include <UiWidget/Layout/SpacerWidget.generated.h>
#include <UiWidget/Layout/VerticalBoxWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/EditableTextBoxWidget.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Text/RichTextStyleSheet.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace rocks::conversation_sample {

namespace {

using commandlet_host::FieldIdOf;
using commandlet_host::MakeAssetText;
using commandlet_host::WidgetAssetBuilder;

// 에셋 문구의 Text id 앞 절반이다(뒤 절반이 번호). 대본은 대사마다 ScriptTextStride칸을 쓴다(화자,
// 본문, 선택지들).
constexpr uint64 ConversationTextIdHigh = 0x434f4e5654455854ull;
constexpr Guid ContinueTextId{ConversationTextIdHigh, 1};
constexpr Guid ChatTitleTextId{ConversationTextIdHigh, 2};
constexpr Guid ChatHintTextId{ConversationTextIdHigh, 3};
constexpr Guid ChatSendTextId{ConversationTextIdHigh, 4};
constexpr uint64 ScriptTextFirst = 0x100;
constexpr uint64 ScriptTextStride = 0x10;
constexpr uint64 ScriptChoiceOffset = 2;

// ViewModel 정의와 결합의 id 앞 절반이다(뒤 절반이 번호 — 다시 써도 같다).
constexpr uint64 ConversationBindingIdHigh = 0x434f4e564d4f4445ull;
constexpr Guid ChoiceDefinition{ConversationBindingIdHigh, 1};
constexpr Guid ChoiceTextBinding{ConversationBindingIdHigh, 2};
constexpr Guid LineDefinition{ConversationBindingIdHigh, 3};
constexpr Guid LineSpeakerBinding{ConversationBindingIdHigh, 4};
constexpr Guid LineBodyBinding{ConversationBindingIdHigh, 5};

constexpr LinearColor SpeakerTint{0.45f, 0.70f, 1.0f, 1.0f};
constexpr LinearColor PanelTint{0.02f, 0.02f, 0.025f, 0.92f};
// 밝은 기본 단추 위의 글자다(Sandbox 메뉴 단추와 같은 색).
constexpr LinearColor ButtonCaptionTint{0.01f, 0.01f, 0.012f, 1.0f};
constexpr float SpeakerFontSize = 20;
constexpr float BodyFontSize = 22;

// 대화 판: 화면 가장자리에서 떨어진 거리(아래는 HUD 동작 표시줄 위), 안쪽 여백, 화자 아래 사이,
// 본문과 선택지 자리의 높이(px)다. 높이를 고정해 대사가 바뀌어도 판이 움직이지 않는다.
constexpr float DialogueSideMargin = 160;
constexpr float DialogueBottomMargin = 96;
constexpr Vec4 DialoguePadding{28, 20, 28, 20};
constexpr float DialogueSpeakerGap = 8;
constexpr float DialogueBodyHeight = 96;
constexpr float DialogueChoicesHeight = 88;
constexpr float DialogueChoiceRowHeight = 40;
constexpr Vec4 DialogueChoicePadding{14, 8, 14, 8};

// 채팅 화면: 바탕 여백(아래는 동작 표시줄 위), 제목, 기록과 입력 줄 사이, 줄 최소 높이와 안쪽
// 간격(px)이다.
constexpr Vec4 ChatPadding{160, 48, 160, 96};
constexpr float ChatTitleFontSize = 28;
constexpr float ChatGap = 12;
constexpr float ChatLineMinHeight = 32;
constexpr float ChatLineInset = 6;
constexpr float ChatSpeakerWidth = 120;
constexpr float ChatFontSize = 18;
constexpr Vec4 ChatSendPadding{16, 4, 16, 4};

// 대본의 선택지와 대사다(글자는 영어·한글 원문을 그대로 섞는다 — 번역 대상이다).
struct ChoiceSource {
    StringView text;
    int32 next = ConversationScriptEnd;
};

struct LineSource {
    StringView speaker;
    StringView body;
    int32 next = ConversationScriptEnd;
    Span<const ChoiceSource> choices;
};

constexpr ChoiceSource GateChoices[] = {{"I am here to trade.", 3}, {"Please show me the way.", 4}};
constexpr LineSource ScriptLines[] = {
    {"Mira",
     "Welcome to the <em>north gate</>. Hold <key name=\"E\"/> near anyone here to hear what they "
     "have seen on the road.",
     1,
     {}},
    {"Mira", "The gate opens at <em>dawn</>. Please hurry!", 2, {}},
    {"Guard", "<shout>Halt!</> What brings you here?", ConversationScriptEnd, GateChoices},
    {"Guard", "The market is <em>left</> of the fountain.", ConversationScriptEnd, {}},
    {"Guard", "Stay close and follow me.", ConversationScriptEnd, {}}};
static_assert(sizeof(ScriptLines) / sizeof(ScriptLines[0]) == ConversationScriptLineCount);

// 고정 id 문구를 out에 넣는다. 오류: Text 만들기 오류.
Result<void> AssignText(Text& out, Guid id, StringView source) noexcept {
    auto made = MakeAssetText(id, source);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    out = Move(made.Value());
    return Result<void>::Success();
}

// 대사 index의 자료를 만든다. 오류: Text 만들기·할당 오류.
Result<void> FillLine(ConversationLine& line, usize index) noexcept {
    const LineSource& source = ScriptLines[index];
    const uint64 base = ScriptTextFirst + index * ScriptTextStride;
    if (auto named = AssignText(line.speaker, Guid{ConversationTextIdHigh, base}, source.speaker);
        !named) {
        return named;
    }

    if (auto written = AssignText(line.body, Guid{ConversationTextIdHigh, base + 1}, source.body);
        !written) {
        return written;
    }

    line.next = source.next;
    for (usize at = 0; at < source.choices.Size(); ++at) {
        ConversationChoice choice;
        choice.next = source.choices[at].next;
        if (auto written = AssignText(choice.text,
                                      Guid{ConversationTextIdHigh, base + ScriptChoiceOffset + at},
                                      source.choices[at].text);
            !written) {
            return written;
        }

        if (auto added = line.choices.TryPushBack(Move(choice)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 스타일 하나를 sheet에 더한다. 오류: 할당 실패.
Result<void> AddStyle(ui::RichTextStyleSheet& sheet, StringView name, ui::WidgetTypeface typeface,
                      float size, LinearColor tint, Allocator& allocator) noexcept {
    ui::RichTextStyle style(allocator);
    if (auto named = style.name.TryAssign(name); !named) {
        return named;
    }

    style.overrideTypeface = true;
    style.typeface = typeface;
    style.overrideFontSize = true;
    style.fontSize = size;
    style.overrideTint = true;
    style.tint = tint;
    return sheet.styles.TryPushBack(Move(style));
}

// parent에 글자 name을 더한다(크기와 색). 오류: Widget 만들기·쓰기 오류.
Result<ObjectHandle> AddLabel(WidgetAssetBuilder& builder, ObjectHandle parent, StringView name,
                              float size, LinearColor tint,
                              const ui::StackSlot* slot = nullptr) noexcept {
    auto label = builder.Add<ui::TextLabelWidget>(parent, name, slot);
    if (!label) {
        return label;
    }

    auto styled =
        builder.Edit<ui::TextLabelWidget>(label.Value(), [&](ui::TextLabelWidget& value) noexcept {
            auto sized = value.SetFontSize(size);
            return sized ? value.SetTint(tint) : Move(sized);
        });
    return styled ? Move(label) : Result<ObjectHandle>::Failure(styled.Error());
}

// 높이가 height로 정해진 상자를 더한다. 오류는 위와 같다.
Result<ObjectHandle> AddFixedHeight(WidgetAssetBuilder& builder, ObjectHandle parent,
                                    StringView name, float height) noexcept {
    auto box = builder.Add<ui::SizeBoxWidget>(parent, name);
    if (!box) {
        return box;
    }

    auto sized =
        builder.Edit<ui::SizeBoxWidget>(box.Value(), [&](ui::SizeBoxWidget& value) noexcept {
            return value.SetHeightOverride(height);
        });
    return sized ? Move(box) : Result<ObjectHandle>::Failure(sized.Error());
}

// 색과 여백이 있는 판을 더한다. 오류는 위와 같다.
Result<ObjectHandle> AddPanel(WidgetAssetBuilder& builder, ObjectHandle parent, StringView name,
                              LinearColor tint, Vec4 padding,
                              const ui::StackSlot* slot = nullptr) noexcept {
    auto panel = builder.Add<ui::BorderWidget>(parent, name, slot);
    if (!panel) {
        return panel;
    }

    auto styled =
        builder.Edit<ui::BorderWidget>(panel.Value(), [&](ui::BorderWidget& value) noexcept {
            auto tinted = value.SetTint(tint);
            return tinted ? value.SetPadding(padding) : Move(tinted);
        });
    return styled ? Move(panel) : Result<ObjectHandle>::Failure(styled.Error());
}

// 목록 name을 더하고 엔트리 에셋·ViewModel·줄 높이를 정한다. 오류는 위와 같다.
Result<ObjectHandle> AddList(WidgetAssetBuilder& builder, ObjectHandle parent, StringView name,
                             AssetId entry, StringView model, float rowHeight,
                             ui::ListRowHeightMode mode,
                             const ui::StackSlot* slot = nullptr) noexcept {
    auto list = builder.Add<ui::ListViewWidget>(parent, name, slot);
    if (!list) {
        return list;
    }

    auto configured = builder.Edit<ui::ListViewWidget>(
        list.Value(), [&](ui::ListViewWidget& value) noexcept -> Result<void> {
            if (auto set = value.SetEntryWidgetAsset(entry); !set) {
                return set;
            }

            if (auto set = value.SetEntryViewModel(model); !set) {
                return set;
            }

            if (auto set = value.SetRowHeightMode(mode); !set) {
                return set;
            }

            return value.SetRowHeight(rowHeight);
        });
    return configured ? Move(list) : Result<ObjectHandle>::Failure(configured.Error());
}

Result<void> BuildChoiceTree(WidgetAssetBuilder& builder) noexcept {
    auto border = AddPanel(builder, {}, ConversationChoiceSelectionName,
                           ConversationChoiceNormalTint, DialogueChoicePadding);
    if (!border) {
        return Result<void>::Failure(border.Error());
    }

    auto label = AddLabel(builder, border.Value(), ConversationChoiceLabelName, ChatFontSize,
                          LinearColor{1, 1, 1, 1});
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    if (auto defined = builder.Define(ChoiceDefinition, ConversationChoiceViewModelName,
                                      GeneratedType<ConversationChoiceViewModel>::Id());
        !defined) {
        return defined;
    }

    return builder.Bind(ChoiceTextBinding, ChoiceDefinition,
                        FieldIdOf<ConversationChoiceViewModel>("text"), label.Value(),
                        FieldIdOf<ui::TextLabelWidget>("text"));
}

// 본문 서식 텍스트다: 시트와 키 데코레이터, 판 폭에 맞춘 줄바꿈.
Result<void> AddDialogueBody(WidgetAssetBuilder& builder, ObjectHandle content) noexcept {
    auto area = AddFixedHeight(builder, content, "BodyArea", DialogueBodyHeight);
    auto body =
        area ? builder.Add<ui::RichTextBlockWidget>(area.Value(), DialogueBodyName) : Move(area);
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    return builder.Edit<ui::RichTextBlockWidget>(
        body.Value(), [](ui::RichTextBlockWidget& value) noexcept -> Result<void> {
            if (auto set = value.SetStyleSheetAsset(ConversationStylesId); !set) {
                return set;
            }

            const ClassRef<ui::RichTextBlockDecorator> decorators[] = {
                ClassRef<ui::RichTextBlockDecorator>::Of<ConversationKeyDecorator>()};
            if (auto set = value.SetDecoratorClasses(decorators); !set) {
                return set;
            }

            return value.SetAutoWrapText(true);
        });
}

Result<void> BuildDialogueTree(WidgetAssetBuilder& builder) noexcept {
    auto root = builder.Add<ui::VerticalBoxWidget>({}, "Root");
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    // 위를 비워 판을 아래에 붙인다.
    const ui::StackSlot spaceSlot{.rule = ui::StackSizeRule::Fill};
    if (auto space = builder.Add<ui::SpacerWidget>(root.Value(), "Space", &spaceSlot); !space) {
        return Result<void>::Failure(space.Error());
    }

    const ui::StackSlot panelSlot{.after = DialogueBottomMargin,
                                  .crossBefore = DialogueSideMargin,
                                  .crossAfter = DialogueSideMargin};
    auto panel = AddPanel(builder, root.Value(), "Panel", PanelTint, DialoguePadding, &panelSlot);
    auto content =
        panel ? builder.Add<ui::VerticalBoxWidget>(panel.Value(), "Content") : Move(panel);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    const ui::StackSlot speakerSlot{.after = DialogueSpeakerGap};
    if (auto speaker = AddLabel(builder, content.Value(), DialogueSpeakerName, SpeakerFontSize,
                                SpeakerTint, &speakerSlot);
        !speaker) {
        return Result<void>::Failure(speaker.Error());
    }

    if (auto body = AddDialogueBody(builder, content.Value()); !body) {
        return body;
    }

    auto area = AddFixedHeight(builder, content.Value(), "ChoicesArea", DialogueChoicesHeight);
    auto choices = area ? AddList(builder, area.Value(), DialogueChoicesName, ConversationChoiceId,
                                  ConversationChoiceViewModelName, DialogueChoiceRowHeight,
                                  ui::ListRowHeightMode::Fixed)
                        : Move(area);
    return choices ? Result<void>::Success() : Result<void>::Failure(choices.Error());
}

Result<void> BuildChatLineTree(WidgetAssetBuilder& builder) noexcept {
    auto row = builder.Add<ui::HorizontalBoxWidget>({}, "Row");
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    // 이름은 첫 줄에 맞춰 위에 둔다.
    const ui::StackSlot nameSlot{.minSize = ChatSpeakerWidth,
                                 .crossBefore = ChatLineInset,
                                 .crossAfter = ChatLineInset,
                                 .alignment = ui::StackAlignment::Start};
    auto speaker =
        AddLabel(builder, row.Value(), ChatLineSpeakerName, ChatFontSize, SpeakerTint, &nameSlot);
    if (!speaker) {
        return Result<void>::Failure(speaker.Error());
    }

    const ui::StackSlot bodySlot{.rule = ui::StackSizeRule::Fill,
                                 .before = ChatGap,
                                 .crossBefore = ChatLineInset,
                                 .crossAfter = ChatLineInset};
    auto body = AddLabel(builder, row.Value(), ChatLineBodyName, ChatFontSize,
                         LinearColor{1, 1, 1, 1}, &bodySlot);
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    if (auto wrapped = builder.Edit<ui::TextLabelWidget>(
            body.Value(),
            [](ui::TextLabelWidget& value) noexcept { return value.SetAutoWrapText(true); });
        !wrapped) {
        return wrapped;
    }

    if (auto defined = builder.Define(LineDefinition, ChatLineViewModelName,
                                      GeneratedType<ChatLineViewModel>::Id());
        !defined) {
        return defined;
    }

    const Guid text = FieldIdOf<ui::TextLabelWidget>("text");
    auto named = builder.Bind(LineSpeakerBinding, LineDefinition,
                              FieldIdOf<ChatLineViewModel>("speaker"), speaker.Value(), text);
    return named ? builder.Bind(LineBodyBinding, LineDefinition,
                                FieldIdOf<ChatLineViewModel>("body"), body.Value(), text)
                 : Move(named);
}

// 입력란과 보내기 버튼 줄이다.
Result<void> AddChatInput(WidgetAssetBuilder& builder, ObjectHandle content) noexcept {
    const ui::StackSlot rowSlot{.before = ChatGap};
    auto row = builder.Add<ui::HorizontalBoxWidget>(content, "InputRow", &rowSlot);
    const ui::StackSlot inputSlot{.rule = ui::StackSizeRule::Fill, .after = ChatGap};
    auto input =
        row ? builder.Add<ui::EditableTextBoxWidget>(row.Value(), ChatInputName, &inputSlot)
            : Result<ObjectHandle>::Failure(row.Error());
    if (!input) {
        return Result<void>::Failure(input.Error());
    }

    Text hint;
    Text caption;
    if (auto made = AssignText(hint, ChatHintTextId, "Write a message"); !made) {
        return made;
    }

    if (auto made = AssignText(caption, ChatSendTextId, "Send"); !made) {
        return made;
    }

    if (auto styled = builder.Edit<ui::EditableTextBoxWidget>(
            input.Value(),
            [&](ui::EditableTextBoxWidget& value) noexcept {
                auto sized = value.SetFontSize(ChatFontSize);
                return sized ? value.SetHintText(hint) : Move(sized);
            });
        !styled) {
        return styled;
    }

    auto button = builder.Add<ui::ButtonWidget>(row.Value(), ChatSendName);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    auto label = AddLabel(builder, button.Value(), "SendLabel", ChatFontSize, ButtonCaptionTint);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    if (auto placed = builder.Place(label.Value(), {.padding = ChatSendPadding,
                                                    .horizontal = ui::StackAlignment::Center,
                                                    .vertical = ui::StackAlignment::Center});
        !placed) {
        return placed;
    }

    return builder.Edit<ui::TextLabelWidget>(
        label.Value(), [&](ui::TextLabelWidget& value) noexcept { return value.SetText(caption); });
}

Result<void> BuildChatTree(WidgetAssetBuilder& builder) noexcept {
    auto backdrop = AddPanel(builder, {}, "Backdrop", PanelTint, ChatPadding);
    auto content =
        backdrop ? builder.Add<ui::VerticalBoxWidget>(backdrop.Value(), "Content") : Move(backdrop);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    const ui::StackSlot titleSlot{.after = ChatGap};
    auto title = AddLabel(builder, content.Value(), "Title", ChatTitleFontSize,
                          LinearColor{1, 1, 1, 1}, &titleSlot);
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    Text name;
    if (auto made = AssignText(name, ChatTitleTextId, "Chat"); !made) {
        return made;
    }

    if (auto named = builder.Edit<ui::TextLabelWidget>(
            title.Value(),
            [&](ui::TextLabelWidget& value) noexcept { return value.SetText(name); });
        !named) {
        return named;
    }

    const ui::StackSlot historySlot{.rule = ui::StackSizeRule::Fill};
    auto history =
        AddList(builder, content.Value(), ChatHistoryName, ChatLineId, ChatLineViewModelName,
                ChatLineMinHeight, ui::ListRowHeightMode::Measured, &historySlot);
    if (!history) {
        return Result<void>::Failure(history.Error());
    }

    return AddChatInput(builder, content.Value());
}

// asset을 열어 controller C의 위젯 에셋으로 짓는다. 오류: Open과 build의 오류.
template <class C>
Result<void> BuildWidget(ObjectRegistry& objects, ObjectHandle asset,
                         Result<void> (*build)(WidgetAssetBuilder&) noexcept) noexcept {
    ObjectAccessScope scope(objects.OwnerAccess());
    WidgetAssetBuilder builder(objects);
    auto opened = builder.Open(asset, ClassRef<ui::UserWidget>::Of<C>());
    return opened ? build(builder) : Move(opened);
}

} // namespace

Result<void> BuildConversationContinueAction(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    return commandlet_host::BuildButtonAction(objects, asset, ContinueTextId,
                                              ConversationContinueDisplayName);
}

Result<void> BuildConversationInputContext(ObjectRegistry& objects, ObjectHandle context,
                                           ObjectHandle action) noexcept {
    return commandlet_host::BindActionKeys(objects, context, action, ConversationContinueActionId,
                                           ConversationContinueKeys);
}

Result<void> BuildConversationStyles(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrow = objects.ResolveForWrite<ui::RichTextStyleSheet>(access, asset);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    ui::RichTextStyleSheet& sheet = *borrow.Value().Get().Value();
    Allocator& allocator = objects.ObjectAllocator();
    if (auto added = AddStyle(sheet, "Default", ui::WidgetTypeface::Regular, BodyFontSize,
                              LinearColor{0.95f, 0.95f, 0.95f, 1}, allocator);
        !added) {
        return added;
    }

    if (auto added = AddStyle(sheet, "em", ui::WidgetTypeface::Bold, BodyFontSize,
                              LinearColor{1.0f, 0.72f, 0.25f, 1}, allocator);
        !added) {
        return added;
    }

    return AddStyle(sheet, "shout", ui::WidgetTypeface::Bold, BodyFontSize * 1.3f,
                    LinearColor{1.0f, 0.32f, 0.24f, 1}, allocator);
}

Result<void> BuildConversationScript(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrow = objects.ResolveForWrite<ConversationScript>(access, asset);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    ConversationScript& script = *borrow.Value().Get().Value();
    for (usize index = 0; index < ConversationScriptLineCount; ++index) {
        ConversationLine line(objects.ObjectAllocator());
        if (auto filled = FillLine(line, index); !filled) {
            return filled;
        }

        if (auto added = script.lines.TryPushBack(Move(line)); !added) {
            return added;
        }
    }

    return script.Validate();
}

Result<void> BuildConversationChoice(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    return BuildWidget<ConversationChoiceEntry>(objects, asset, &BuildChoiceTree);
}

Result<void> BuildConversationScreen(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    return BuildWidget<DialogueScreen>(objects, asset, &BuildDialogueTree);
}

Result<void> BuildChatLine(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    return BuildWidget<ui::UserWidget>(objects, asset, &BuildChatLineTree);
}

Result<void> BuildChatScreen(ObjectRegistry& objects, ObjectHandle asset) noexcept {
    return BuildWidget<ChatScreen>(objects, asset, &BuildChatTree);
}

} // namespace rocks::conversation_sample
