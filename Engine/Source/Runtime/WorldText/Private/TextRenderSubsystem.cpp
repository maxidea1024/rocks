#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <WorldText/TextRenderComponent.generated.h>
#include <WorldText/TextRenderComponent.h>
#include <WorldText/TextRenderSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::TextRenderSubsystem)

// Docs/Design/Font 18.5·18.7절.
namespace rocks {

TextRenderSubsystem::TextRenderSubsystem(Allocator& allocator) noexcept
    : texts_(allocator), stale_(allocator) {
}

TextRenderSubsystem::~TextRenderSubsystem() = default;

WorldSubsystemType TextRenderSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<TextRenderSubsystem>();
    type.name = "TextRender";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto made = UniquePtr<TextRenderSubsystem>::TryMake(allocator, allocator);
        return made ? Result<UniquePtr<WorldSubsystem>>::Success(
                          UniquePtr<WorldSubsystem>(Move(made.Value())))
                    : Result<UniquePtr<WorldSubsystem>>::Failure(made.Error());
    };
    type.shouldCreate = &WorldSubsystemWithPreview;
    return type;
}

TextContextSnapshot TextRenderSubsystem::ContextFor(WorldKind kind) noexcept {
    return kind == WorldKind::Game || kind == WorldKind::Tryout ? CurrentTextContext()
                                                                : TextContextSnapshot::Source();
}

Result<void> TextRenderSubsystem::Add(ObjectHandle component) noexcept {
    auto added = texts_.Add(component);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

void TextRenderSubsystem::Remove(ObjectHandle component) noexcept {
    (void)texts_.Erase(component);
}

Result<void> TextRenderSubsystem::RequestRefresh(ObjectHandle component) noexcept {
    return stale_.TryPushBack(component);
}

Result<void> TextRenderSubsystem::Initialize(World& world) noexcept {
    context_ = ContextFor(world.Kind());
    return Result<void>::Success();
}

void TextRenderSubsystem::Deinitialize(World&) noexcept {
    texts_.Reset();
    stale_.Reset();
}

void TextRenderSubsystem::OnTick(World& world, const TickContext&) noexcept {
    // 게임은 프레임 끝에 한 번만 한다. 여기서도 하면 이 뒤에 바뀐 글의 메시를 두 번 만든다.
    if (world.Kind() != WorldKind::Game && world.Kind() != WorldKind::Tryout) {
        Refresh(world);
    }
}

void TextRenderSubsystem::OnFrameEnd(World& world, const TickContext&) noexcept {
    Refresh(world);
}

void TextRenderSubsystem::Refresh(World& world) noexcept {
    TextContextSnapshot context = ContextFor(world.Kind());
    if (context.Revision() != context_.Revision()) {
        context_ = Move(context);
        texts_.ForEach([&](const ObjectHandle& text) noexcept {
            (void)world.With<TextRenderComponent>(
                text,
                [](TextRenderComponent& component) noexcept { component.OnLanguageChanged(); });
        });
    }

    // 부탁한 뒤 사라진 컴포넌트는 With가 거른다.
    for (usize index = 0; index < stale_.Size(); ++index) {
        (void)world.With<TextRenderComponent>(
            stale_[index],
            [](TextRenderComponent& component) noexcept { component.RefreshDrawing(); });
    }

    stale_.Clear();
}

} // namespace rocks
