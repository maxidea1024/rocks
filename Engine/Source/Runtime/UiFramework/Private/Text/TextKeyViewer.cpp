#include <UiFramework/Text/TextKeyViewer.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextKey.h>
#include <Localization/TextKeyView.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTextKeyViewer{"UiFramework"};

// 줄 조각이다(7.8절 "보이는 줄").
constexpr StringView KeyViewStateOpen = "  (";
constexpr StringView KeyViewAreaSeparator = " \xC2\xB7 ";
constexpr StringView KeyViewStateClose = ")";
constexpr StringView KeyViewIdPrefix = "id ";
// 리플렉션 메타데이터 문구(6.2절 — 키 없이 TextId)의 머리다.
constexpr StringView KeyViewMetadataPrefix = "meta ";
constexpr StringView KeyViewLineBreak = "\n";
constexpr StringView KeyViewNotLocalized = "Not localized (value or invariant text)";
constexpr StringView KeyViewMoreParts = "\xE2\x80\xA6"
                                        "and more";
// 고른 문구를 받을 쪽이 있을 때 툴팁 끝에 더하는 줄이다.
constexpr StringView KeyViewPickLine = "\nCtrl+Alt+Shift+K to translate";

// TextId 표기다(Core Guid "{}" — 36자 소문자 표준형).
constexpr StringView KeyViewIdFormat = "{}";
// Guid 표준형 36자가 할당 없이 들어가는 크기다(NUL 포함).
constexpr usize KeyViewIdInlineBytes = 40;

// pieces를 차례로 out 끝에 붙인다.
Result<void> AppendKeyViewPieces(String& out, Span<const StringView> pieces) noexcept {
    for (const StringView piece : pieces) {
        if (auto appended = out.TryAppend(piece); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 부분 하나의 줄을 out 끝에 붙인다.
Result<void> AppendKeyViewLine(const Text& part, const TextContextSnapshot& context,
                               String& out) noexcept {
    TextKeyPartIdentity identity;
    if (auto read = ReadTextKeyPart(part, identity); !read) {
        return read;
    }

    auto state = DescribeTextKeyPart(part, context);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    const StringView stateName = TextKeyStateName(state.Value());
    if (!identity.key.IsEmpty()) {
        const StringView pieces[] = {
            identity.key,         KeyViewStateOpen, TextKeyArea(identity.key),
            KeyViewAreaSeparator, stateName,        KeyViewStateClose};
        return AppendKeyViewPieces(out, Span<const StringView>(pieces));
    }

    StringBuilder<KeyViewIdInlineBytes> id(out.GetAllocator());
    if (auto formatted = id.TryAppendFormat(KeyViewIdFormat, identity.id); !formatted) {
        return formatted;
    }

    const StringView prefix = identity.metadata ? KeyViewMetadataPrefix : KeyViewIdPrefix;
    const StringView pieces[] = {prefix, id.View(), KeyViewStateOpen, stateName, KeyViewStateClose};
    return AppendKeyViewPieces(out, Span<const StringView>(pieces));
}

Result<void> BuildKeyViewLines(const Text& text, const TextContextSnapshot& context,
                               String& out) noexcept {
    Array<Text> parts(out.GetAllocator());
    auto collected = CollectTextKeyParts(text, parts, TextKeyViewMaxParts);
    if (!collected) {
        return Result<void>::Failure(collected.Error());
    }

    if (parts.IsEmpty()) {
        return out.TryAppend(KeyViewNotLocalized);
    }

    for (usize index = 0; index < parts.Size(); ++index) {
        if (index > 0) {
            if (auto separated = out.TryAppend(KeyViewLineBreak); !separated) {
                return separated;
            }
        }

        if (auto line = AppendKeyViewLine(parts[index], context, out); !line) {
            return line;
        }
    }

    if (collected.Value()) {
        const StringView pieces[] = {KeyViewLineBreak, KeyViewMoreParts};
        return AppendKeyViewPieces(out, Span<const StringView>(pieces));
    }

    return Result<void>::Success();
}

// 요소가 그려지는지다(숨긴 요소와 그 아래는 키 보기 대상이 아니다).
bool IsKeyViewShown(const Element& element) noexcept {
    const Visibility visibility = element.GetVisibility();
    return visibility != Visibility::Collapsed && visibility != Visibility::Hidden;
}

// geometry의 창 영역이 position을 덮는지다(최대 변은 제외 — hit 판정과 같다).
bool KeyViewGeometryHolds(const Geometry& geometry, Vec2 position) noexcept {
    auto bounds = geometry.WindowBounds();
    if (!bounds) {
        return false;
    }

    const Box2<float>& box = bounds.Value();
    return position.x >= box.min.x && position.x < box.max.x && position.y >= box.min.y &&
           position.y < box.max.y;
}

// 요소의 창 영역이 position을 덮는지다.
bool KeyViewCovers(const Element& element, Vec2 position) noexcept {
    return KeyViewGeometryHolds(element.GetGeometry(), position);
}

TextLabel* AsBoundKeyViewLabel(Element& element) noexcept {
    TextLabel* label = ElementCast<TextLabel>(&element);
    return label && label->IsTextBound() ? label : nullptr;
}

// 자르는 요소면 그 clip 영역이 position을 덮을 때만 자식으로 내려간다(잘려 안 보이는 자손은
// 대상이 아니다 — 그리기·hit 판정과 같은 clip).
bool KeyViewReachesChildren(const Element& node, Vec2 position) noexcept {
    return !node.ClipsToBounds() || KeyViewGeometryHolds(node.ClipGeometry(), position);
}

// node 아래(node 포함)에서 position을 덮는 가장 안쪽의 보이는 묶인 레이블이다. 그리는 자식
// (ActiveChildren — Switcher의 숨은 페이지 등은 빠진다)만 걷고, 겹치면 나중 자식(위에 그려진
// 것)이 먼저다.
TextLabel* FindKeyViewLabelBelow(Element& node, Vec2 position) noexcept {
    if (!IsKeyViewShown(node)) {
        return nullptr;
    }

    if (KeyViewReachesChildren(node, position)) {
        const Span<const SharedPtr<Element>> children = node.ActiveChildren();
        for (usize index = children.Size(); index > 0; --index) {
            if (const SharedPtr<Element>& child = children[index - 1]) {
                if (TextLabel* found = FindKeyViewLabelBelow(*child, position)) {
                    return found;
                }
            }
        }
    }

    TextLabel* label = AsBoundKeyViewLabel(node);
    return label && KeyViewCovers(node, position) ? label : nullptr;
}

// node 아래(node 포함)의 보이는 묶인 레이블을 세고 마지막 것을 found에 둔다. 둘을 넘으면 멈춘다.
// 그리는 자식만 걷고, 자르는 요소는 position이 그 clip 안일 때만 내려간다.
void CountKeyViewLabels(Element& node, Vec2 position, usize& count, TextLabel*& found) noexcept {
    if (count > 1 || !IsKeyViewShown(node)) {
        return;
    }

    if (TextLabel* label = AsBoundKeyViewLabel(node)) {
        ++count;
        found = label;
    }

    if (!KeyViewReachesChildren(node, position)) {
        return;
    }

    for (const SharedPtr<Element>& child : node.ActiveChildren()) {
        if (child) {
            CountKeyViewLabels(*child, position, count, found);
        }
    }
}

// hit은 맞은 요소, content는 창 내용 루트(Application::GetContentRoot)다.
TextLabel* FindKeyViewLabel(Element& hit, const Element* content, Vec2 position) noexcept {
    if (TextLabel* below = FindKeyViewLabelBelow(hit, position)) {
        return below;
    }

    // 버튼 여백처럼 레이블 밖이지만 맞은 요소(내용 루트가 아님)에 묶인 레이블이 하나뿐이면
    // 그것이다. 레이블은 자식을 갖지 않으므로 조상 쪽은 찾지 않는다.
    if (&hit == content) {
        return nullptr;
    }

    usize count = 0;
    TextLabel* only = nullptr;
    CountKeyViewLabels(hit, position, count, only);
    return count == 1 ? only : nullptr;
}

// text에 번역 대상 부분이 있는지다. 이력을 걷지 못하면(한도 초과) 있는 것으로 본다 — 키 보기 줄이
// 그 오류를 남긴다.
bool HasKeyViewParts(const Text& text, Allocator& allocator) noexcept {
    Array<Text> parts(allocator);
    return !CollectTextKeyParts(text, parts, 1) || !parts.IsEmpty();
}

} // namespace

Result<void> DescribeTextKeyLines(const Text& text, const TextContextSnapshot& context,
                                  String& out) noexcept {
    out.Clear();
    auto built = BuildKeyViewLines(text, context, out);
    if (!built) {
        out.Clear();
    }

    return built;
}

Result<UniquePtr<TextKeyViewer>>
TextKeyViewer::Attach(Application& app, Allocator& allocator,
                      const SharedPtr<TextShaper>& shaper) noexcept {
    if (!shaper) {
        return Result<UniquePtr<TextKeyViewer>>::Failure(ErrorCode::InvalidArgument);
    }

    auto viewer = UniquePtr<TextKeyViewer>::TryMake(allocator, AttachKey{}, app, allocator, shaper);
    if (!viewer) {
        return Result<UniquePtr<TextKeyViewer>>::Failure(viewer.Error());
    }

    TextKeyViewer* self = viewer.Value().Get();
    auto added = app.AddInputPreprocessor(
        Application::InputPreprocessor::CreateLambda(
            [self](const InputPreview& input) noexcept { return self->Preview(input); }),
        {.stage = InputPreprocessorStage::Engine});
    if (!added) {
        return Result<UniquePtr<TextKeyViewer>>::Failure(added.Error());
    }

    self->preprocessor_ = added.Value();
    return Result<UniquePtr<TextKeyViewer>>::Success(Move(viewer.Value()));
}

TextKeyViewer::TextKeyViewer(AttachKey, Application& app, Allocator& allocator,
                             const SharedPtr<TextShaper>& shaper) noexcept
    : app_(app), allocator_(allocator), shaper_(shaper), pointers_(allocator) {
}

TextKeyViewer::~TextKeyViewer() noexcept {
    if (preprocessor_ != 0) {
        app_.RemoveInputPreprocessor(preprocessor_);
    }
}

bool TextKeyViewer::Preview(const InputPreview& input) noexcept {
    if (input.pointer) {
        // 마우스 위치만 기억한다(placed 툴팁은 마우스 이동·누름으로 닫힌다 — 터치·펜 자리에
        // 열면 닫을 포인터가 없다).
        if (input.pointer->source == PointerSource::Mouse) {
            Remember(input.user, input.pointer->position);
        }

        return false;
    }

    const input::InputEvent* key = input.key;
    if (!key || key->type != input::InputEventType::KeyDown || key->repeat ||
        key->key != input::Key::K || !app_.IsControlDown(input.user) ||
        !app_.IsAltDown(input.user) || app_.IsSuperDown(input.user)) {
        return false;
    }

    if (!app_.IsShiftDown(input.user)) {
        Show(input.user);
        return true;
    }

    if (!onTextPicked_.IsBound()) {
        return false;
    }

    Pick(input.user);
    return true;
}

void TextKeyViewer::SetOnTextPicked(TextPickHandler&& handler) noexcept {
    onTextPicked_ = Move(handler);
}

void TextKeyViewer::Remember(uint32 user, Vec2 position) noexcept {
    for (PointerPlace& place : pointers_) {
        if (place.user == user) {
            place.position = position;
            return;
        }
    }

    if (auto added = pointers_.TryPushBack({user, position}); !added) {
        Log::Error(LogTextKeyViewer,
                   "The key viewer could not remember the pointer of user {User} ({Error})", user,
                   ErrorCodeName(added.Error()));
    }
}

TextLabel* TextKeyViewer::FindLabel(uint32 user, Vec2& position) const noexcept {
    bool known = false;
    for (const PointerPlace& candidate : pointers_) {
        if (candidate.user == user) {
            position = candidate.position;
            known = true;
        }
    }

    // 창 내용 안에서만 찾는다(툴팁 임시 호스트·팝업 층 제외). 비활성 요소도 맞힌다(툴팁처럼 —
    // 비활성 버튼의 문구도 볼 수 있다).
    Element* windowContent = app_.GetContentRoot();
    Element* start = nullptr;
    if (known && windowContent) {
        start = windowContent->HitTest(position, true);
        if (!start) {
            start = windowContent;
        }
    }

    TextLabel* label = start ? FindKeyViewLabel(*start, windowContent, position) : nullptr;
    if (!label) {
        Log::Info(LogTextKeyViewer, "No bound text under the pointer");
    }

    return label;
}

void TextKeyViewer::Pick(uint32 user) noexcept {
    Vec2 position{};
    TextLabel* label = FindLabel(user, position);
    if (!label) {
        return;
    }

    const UiHostServices* host = label->FindUiHostServices();
    if (!host) {
        Log::Error(LogTextKeyViewer, "The text under the pointer has no host text context");
        return;
    }

    if (!HasKeyViewParts(label->BoundText(), allocator_)) {
        // 번역할 것이 없는 문구다. 까닭을 툴팁으로 보인다.
        Show(user);
        return;
    }

    // 받는 쪽이 화면을 바꿔 레이블이 없어질 수 있으므로 사본을 넘긴다.
    const Text text = label->BoundText().Clone();
    const TextContextSnapshot context = host->TextContext();
    const auto bounds = label->GetGeometry().WindowBounds();
    onTextPicked_.Execute(text, context, bounds ? bounds.Value() : Box2<float>{});
}

void TextKeyViewer::Show(uint32 user) noexcept {
    Vec2 position{};
    TextLabel* label = FindLabel(user, position);
    if (!label) {
        return;
    }

    const UiHostServices* host = label->FindUiHostServices();
    if (!host) {
        Log::Error(LogTextKeyViewer, "The text under the pointer has no host text context");
        return;
    }

    String lines(allocator_);
    if (auto described = DescribeTextKeyLines(label->BoundText(), host->TextContext(), lines);
        !described) {
        Log::Error(LogTextKeyViewer, "The text key lines could not be built ({Error})",
                   ErrorCodeName(described.Error()));
        return;
    }

    if (onTextPicked_.IsBound() && HasKeyViewParts(label->BoundText(), allocator_)) {
        if (auto hinted = lines.TryAppend(KeyViewPickLine); !hinted) {
            Log::Error(LogTextKeyViewer, "The text key lines could not be built ({Error})",
                       ErrorCodeName(hinted.Error()));
            return;
        }
    }

    auto content =
        MakePlainLabel(allocator_, shaper_, Text::FromValue(lines.View()), ToolTipTextSize(*label));
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!content || !tip) {
        Log::Error(LogTextKeyViewer, "The text key tool tip could not be made ({Error})",
                   ErrorCodeName(!content ? content.Error() : tip.Error()));
        return;
    }

    if (auto constructed = tip.Value()->Construct({.text = content.Value()}); !constructed) {
        Log::Error(LogTextKeyViewer, "The text key tool tip could not be made ({Error})",
                   ErrorCodeName(constructed.Error()));
        return;
    }

    if (auto shown = app_.ShowToolTipAt(user, tip.Value(), position); !shown) {
        Log::Error(LogTextKeyViewer, "The text key tool tip could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::ui
