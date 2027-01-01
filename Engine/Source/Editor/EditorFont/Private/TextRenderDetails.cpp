#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextRenderDetails.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>
#include <WorldText/TextRenderComponent.generated.h>
#include <WorldText/TextRenderComponent.h>
#include <WorldText/TextRenderSubsystem.h>

namespace rocks::editor {

namespace {

namespace text_render_details_file {

constexpr TextLiteral OnDemandText =
    Loc("FontEditor.TextRender.OnDemandFont",
        "On demand fonts are not drawn by text render components. Choose a prebaked font.");
constexpr TextLiteral InvalidText =
    Loc("FontEditor.TextRender.InvalidFont",
        "This font has invalid data and is not drawn. Bake it again in the font editor.");

// 고른 컴포넌트들의 글꼴 상태다. 글꼴 칸의 행이 쥐므로 보기가 행을 놓으면 알림도 끊긴다.
struct FontStates {
    struct Entry {
        ObjectHandle text;
        TextRenderFontState state = TextRenderFontState::Unread;
    };

    explicit FontStates(Allocator& allocator) noexcept : entries(allocator) {
    }

    // 칸 아래에 보일 상태다.
    TextRenderFontState Shown() const noexcept {
        TextRenderFontState shown = TextRenderFontState::Drawable;
        for (const Entry& entry : entries) {
            if (entry.state == TextRenderFontState::OnDemand) {
                return entry.state;
            }

            if (entry.state == TextRenderFontState::Invalid) {
                shown = entry.state;
            }
        }

        return shown;
    }

    void OnChanged(ObjectHandle text, TextRenderFontState state) noexcept {
        const TextRenderFontState before = Shown();
        for (Entry& entry : entries) {
            if (entry.text == text) {
                entry.state = state;
            }
        }

        if (Shown() != before) {
            refresh.Request();
        }
    }

    Array<Entry> entries;
    InspectorRefreshRequest refresh;
};

// 고른 컴포넌트들의 지금 상태를 적고 알림을 건다. 대상은 한 문서의 것이라 World가 하나다.
Result<void> Follow(InspectorLayoutBuilder& layout, const SharedPtr<FontStates>& states) noexcept {
    TextRenderSubsystem* texts = nullptr;
    for (const ObjectHandle target : layout.Targets()) {
        auto resolved = layout.Registry().Resolve<TextRenderComponent>(layout.Access(), target);
        auto text = resolved ? resolved.Value().Get()
                             : Result<TextRenderComponent*>::Failure(resolved.Error());
        if (!text) {
            continue;
        }

        const TextRenderComponent& component = *text.Value();
        if (auto added = states->entries.TryPushBack({target, component.FontState()}); !added) {
            return Result<void>::Failure(added.Error());
        }

        // 클래스 기본값 화면의 컴포넌트는 World에 없다.
        if (texts == nullptr && component.HasWorld()) {
            texts = component.GetWorld().GetSubsystem<TextRenderSubsystem>();
        }
    }

    if (texts == nullptr) {
        return Result<void>::Success();
    }

    auto followed = texts->FontStateChanged().TryAddWeakLambda(
        states, [followers = states.Get()](ObjectHandle text, TextRenderFontState state) noexcept {
            followers->OnChanged(text, state);
        });
    return followed ? Result<void>::Success() : Result<void>::Failure(followed.Error());
}

} // namespace text_render_details_file

} // namespace

Text TextRenderFontWarning(TextRenderFontState state) noexcept {
    switch (state) {
    case TextRenderFontState::OnDemand:
        return Text(text_render_details_file::OnDemandText);
    case TextRenderFontState::Invalid:
        return Text(text_render_details_file::InvalidText);
    case TextRenderFontState::Unread:
    case TextRenderFontState::Drawable:
        break;
    }

    return Text();
}

Result<void> LayoutTextRender(InspectorLayoutBuilder& layout) noexcept {
    using text_render_details_file::FontStates;
    // World의 알림 목록에 남을 수 있으므로 World 객체들의 allocator를 쓴다.
    Allocator& allocator = layout.Registry().ObjectAllocator();
    auto states = SharedPtr<FontStates>::TryMake(allocator, allocator);
    if (!states) {
        return Result<void>::Failure(states.Error());
    }

    states.Value()->refresh = layout.RefreshRequest();
    if (auto followed = text_render_details_file::Follow(layout, states.Value()); !followed) {
        return followed;
    }

    InspectorFieldEdit edit;
    edit.nameWarning = TextRenderFontWarning(states.Value()->Shown());
    // 칸은 늘 켜져 있다. 행이 살아 있는 동안 상태를 쥐려고 건다.
    edit.enabled =
        Delegate<bool()>::CreateLambda([kept = states.Value()]() noexcept { return true; });
    return layout.EditField("font", Move(edit));
}

Result<void> RegisterTextRenderLayout(InspectorClassLayouts& layouts) noexcept {
    return layouts.Register(ObjectTypeIdOf<TextRenderComponent>(), TextRenderLayoutOwner,
                            &LayoutTextRender);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
