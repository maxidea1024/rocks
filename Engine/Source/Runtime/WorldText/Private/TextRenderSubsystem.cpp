#include "TextRenderPageMaterials.h"

#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldText/TextRenderComponent.generated.h>
#include <WorldText/TextRenderComponent.h>
#include <WorldText/TextRenderSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::TextRenderSubsystem)

// Docs/Design/Font 18.5·18.7절.
namespace rocks {

TextRenderSubsystem::TextRenderSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), texts_(allocator), stale_(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      fontStateChanged_(allocator)
#endif
{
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

Result<RuntimeMaterialId> TextRenderSubsystem::AcquirePageMaterial(const SceneMaterialRef& parent,
                                                                   AssetId page) noexcept {
    RuntimeMaterialStore* const store = MaterialStore();
    if (store == nullptr || !pageMaterials_) {
        return Result<RuntimeMaterialId>::Failure(ErrorCode::NotReady);
    }

    return pageMaterials_->Acquire(*store, detail::TextRenderPageKey{parent, page});
}

void TextRenderSubsystem::ReleasePageMaterial(const SceneMaterialRef& parent,
                                              AssetId page) noexcept {
    if (pageMaterials_) {
        pageMaterials_->Release(detail::TextRenderPageKey{parent, page});
    }
}

RuntimeMaterialStore* TextRenderSubsystem::MaterialStore() const noexcept {
    auto* const scene = world_ != nullptr ? world_->GetSubsystem<RenderSceneSubsystem>() : nullptr;
    return scene != nullptr ? &scene->RuntimeMaterials() : nullptr;
}

bool TextRenderSubsystem::WantsEditorFrame() const noexcept {
    const RuntimeMaterialStore* const store = pageMaterials_ ? MaterialStore() : nullptr;
    return !stale_.IsEmpty() || (store != nullptr && pageMaterials_->NeedsUpdate(*store));
}

Result<void> TextRenderSubsystem::Initialize(World& world) noexcept {
    auto made = UniquePtr<detail::TextRenderPageMaterials>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    pageMaterials_ = Move(made.Value());
    world_ = &world;
    context_ = ContextFor(world.Kind());
    return Result<void>::Success();
}

void TextRenderSubsystem::Deinitialize(World&) noexcept {
    texts_.Reset();
    stale_.Reset();
    // 만든 머티리얼은 World의 저장소와 함께 없어진다.
    pageMaterials_.Reset();
    world_ = nullptr;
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

    // 부탁한 뒤 사라진 컴포넌트는 With가 거른다. 이 동안 다시 부탁한 것(메모리가 모자라 그리지 못한
    // 글자)은 다음 프레임에 한다.
    const usize count = stale_.Size();
    for (usize index = 0; index < count; ++index) {
        const ObjectHandle text = stale_[index];
        (void)world.With<TextRenderComponent>(
            text, [](TextRenderComponent& component) noexcept { component.RefreshDrawing(); });
    }

    (void)stale_.TryRemoveAt(0, count);
    // 글자들이 쓸 머티리얼을 정한 뒤에 한다. 다시 쓰게 된 것은 지우지 않는다.
    if (RuntimeMaterialStore* const store = MaterialStore(); store != nullptr && pageMaterials_) {
        pageMaterials_->Update(*store);
    }
}

} // namespace rocks
