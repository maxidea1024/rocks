#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsLayout.h"

#include "EditorMeshLog.h"

#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialUsedTextures.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UiCore/Brush.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 슬롯 줄의 텍스처 메뉴다(Docs/Design/MeshEditor 8.7.1절 — UE FMaterialItemView의 텍스처 콤보,
// MaterialList.cpp 216–235·369–426행).
namespace rocks::editor {

namespace {

// UE 문구의 "content browser"는 Rocks 이름인 Asset Browser다.
constexpr TextLiteral TexturesToolTipText =
    Loc("MeshEditor.Details.MaterialSlots.Textures.ToolTip",
        "Find the material's textures in the Asset Browser");
constexpr TextLiteral NoTexturesToolTipText =
    Loc("MeshEditor.Details.MaterialSlots.Textures.NoneToolTip",
        "Find the material's textures in the Asset Browser (no texture)");
constexpr TextLiteral MaterialTexturesToolTipText =
    Loc("MeshEditor.Details.MaterialSlots.Textures.MaterialToolTip",
        "Find {MaterialName}'s textures in the Asset Browser");
constexpr TextLiteral BrowseTextureToolTipText =
    Loc("MeshEditor.Details.MaterialSlots.Textures.BrowseToolTip",
        "Find this texture in the Asset Browser");

// 단추 아이콘 크기다(UE 16×16 클래스 아이콘).
constexpr Vec2 TexturesIconSize{16, 16};

// 대소문자를 가리지 않는 이름 순서다(같으면 byte 순).
bool NameBefore(StringView left, StringView right) noexcept {
    const auto lower = [](char value) noexcept {
        return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
    };
    const usize count = left.ByteCount() < right.ByteCount() ? left.ByteCount() : right.ByteCount();
    for (usize index = 0; index < count; ++index) {
        const auto a = static_cast<uint8>(lower(left.Data()[index]));
        const auto b = static_cast<uint8>(lower(right.Data()[index]));
        if (a != b) {
            return a < b;
        }
    }

    if (left.ByteCount() != right.ByteCount()) {
        return left.ByteCount() < right.ByteCount();
    }

    for (usize index = 0; index < count; ++index) {
        const auto a = static_cast<uint8>(left.Data()[index]);
        const auto b = static_cast<uint8>(right.Data()[index]);
        if (a != b) {
            return a < b;
        }
    }

    return false;
}

} // namespace

Result<void> MeshDetailsLayout::ReadUsedTextures(ObjectHandle material,
                                                 Array<UsedTexture>& out) noexcept {
    out.Clear();
    if (material.IsNull()) {
        return Result<void>::Success();
    }

    if (assets_.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    EditorPackageSet& set = assets_.assets->Packages();
    ObjectRegistry& registry = set.Registry();
    if (!catalog_) {
        if (registry.Names() == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto made =
            UniquePtr<MaterialCookCatalog>::TryMake(allocator_, allocator_, *registry.Names());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto ready = made.Value()->Initialize(); !ready) {
            return ready;
        }

        catalog_ = Move(made.Value());
    }

    // 모으기가 연 함수·텍스처 패키지는 닫지 않는다: 닫으면 공용 에셋 실행 취소 기록이 비워진다
    // (AssetEditing::OnClosed — 저장 전 hook과 같은 규칙, UE도 올린 텍스처를 그대로 둔다).
    uint64 opens = 0;
    EditorDependencyOpener opener(set, opens);
    const MaterialCookGatherContext gather{.registry = &registry,
                                           .access = set.Access(),
                                           .opener = &opener,
                                           .nodes = &catalog_->Nodes()};
    Array<ObjectHandle> textures(allocator_);
    Result<void> read = Result<void>::Success();
    if (auto used = CollectMaterialUsedTextures(gather, catalog_->Catalog(), material, textures);
        !used) {
        read = Result<void>::Failure(used.Error());
    }

    for (usize index = 0; read && index < textures.Size(); ++index) {
        read = AddUsedTexture(textures[index], out);
    }

    if (!read) {
        out.Clear();
    }

    return read;
}

Result<void> MeshDetailsLayout::AddUsedTexture(ObjectHandle texture,
                                               Array<UsedTexture>& out) noexcept {
    EditorPackageSet& set = assets_.assets->Packages();
    auto package = set.Registry().GetOutermost(set.Access(), texture);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    const EditorPackageInfo* info = set.FindByPackage(package.Value());
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    UsedTexture entry(allocator_);
    entry.id = info->id;
    if (auto named = AssetNameOf(texture, entry.name); !named) {
        return named;
    }

    usize at = 0;
    while (at < out.Size() && !NameBefore(entry.name.View(), out[at].name.View())) {
        ++at;
    }

    return out.TryInsert(Move(entry), at);
}

Text MeshDetailsLayout::TexturesToolTip(ObjectHandle material, const Result<void>& read,
                                        bool any) const noexcept {
    String name(allocator_);
    if (material.IsNull() || !read || (any && !AssetNameOf(material, name))) {
        return Text(TexturesToolTipText);
    }

    return any ? Text::Format(Text(MaterialTexturesToolTipText),
                              {{"MaterialName", Text::FromValue(name.View())}})
               : Text(NoTexturesToolTipText);
}

Text MeshDetailsLayout::RefreshTextures(uint32 slot, ui::ComboButton& combo) noexcept {
    const ObjectHandle material = SlotMaterials(slot).material;
    Array<UsedTexture> textures(allocator_);
    const auto read = ReadUsedTextures(material, textures);
    if (!read) {
        Warn("list the textures of a slot material", read.Error());
    }

    // 모으지 못했으면 켜 둔다(펼치면 까닭을 Warning으로 남긴다 — 8.7.1절 5).
    combo.SetEnabled(!material.IsNull() && (!read || !textures.IsEmpty()));
    return TexturesToolTip(material, read, !textures.IsEmpty());
}

void MeshDetailsLayout::DeferTextures(uint32 slot,
                                      const SharedPtr<ui::ComboButton>& combo) noexcept {
    SlotWidgets& widgets = slotWidgets_[slot];
    combo->SetEnabled(!widgets.texturesMaterial.IsNull());
    widgets.texturesTimer.Reset();
    // 화면에 없는 단추는 툴팁이나 메뉴를 열 때 맞춘다.
    ui::Application* app = ui::Application::Find(*combo);
    if (app == nullptr || widgets.texturesMaterial.IsNull()) {
        return;
    }

    auto timer = app->StartFrameTimer(
        combo, Delegate<void(double)>::CreateLambda([weak = WeakFromThis(), slot](double) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->RunDeferredTextures(slot);
            }
        }));
    if (!timer) {
        Warn("schedule the texture list of a slot material", timer.Error());
        return;
    }

    widgets.texturesTimer = Move(timer.Value());
}

void MeshDetailsLayout::RunDeferredTextures(uint32 slot) noexcept {
    if (!started_ || slot >= slotWidgets_.Size()) {
        return;
    }

    // 한 번만 돈다(Application이 실행 중인 타이머를 쥐므로 여기서 놓아도 된다).
    slotWidgets_[slot].texturesTimer.Reset();
    if (const SharedPtr<ui::ComboButton> combo = slotWidgets_[slot].textures.Lock()) {
        (void)RefreshTextures(slot, *combo);
    }
}

Result<SharedPtr<ui::ComboButton>> MeshDetailsLayout::MakeTexturesCombo(Allocator& allocator,
                                                                        uint32 slot) noexcept {
    using ComboResult = Result<SharedPtr<ui::ComboButton>>;
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto made = SharedPtr<ui::ComboButton>::TryMake(allocator, allocator);
    if (!image || !made) {
        return ComboResult::Failure(!image ? image.Error() : made.Error());
    }

    // 텍스처 종류 아이콘이다(종류가 등록되지 않은 화면 — 시험 — 은 빈 자리다).
    const AssetKindDesc* kind =
        assets_.kinds != nullptr ? assets_.kinds->Find(ObjectTypeIdOf<Texture2D>()) : nullptr;
    image.Value()->SetDesiredSize(TexturesIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> built = Result<void>::Success();
    if (kind != nullptr) {
        built = image.Value()->SetStyleBrush(
            ui::StyleBrush::Svg(kind->icon, TexturesIconSize, ui::ThemeSlot::Foreground));
    }

    const SharedPtr<ui::ComboButton>& combo = made.Value();
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    ui::ComboButton* raw = combo.Get();
    if (built) {
        built = combo->Construct(
            {.content = image.Value(),
             .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda([weak, raw, slot]() noexcept {
                 const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                 return layout ? layout->MakeTexturesMenu(*raw, slot)
                               : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
             })});
    }

    if (built) {
        built =
            combo->SetThemeComboStyle(ui::SimpleComboBoxStyleName, ui::DefaultSimpleComboBoxStyle);
    }

    if (built) {
        built =
            combo->SetAccessibility(Text(TexturesToolTipText), {}, ui::AccessibleBehavior::Custom,
                                    ui::AccessibleBehavior::Auto, false);
    }

    if (built) {
        // 툴팁을 열 때 다시 모은다: 다른 창에서 머티리얼을 고친 뒤에도 켜짐과 글이 맞는다(UE는
        // 프레임마다 센다).
        built = combo->SetToolTipFactory(
            ui::Element::ToolTipFactory::CreateLambda(
                [weak, raw, slot, &allocator]() noexcept -> Result<SharedPtr<ui::Element>> {
                    const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                    if (!layout || !layout->started_) {
                        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
                    }

                    auto label = ui::MakePlainLabel(allocator, layout->rowUi_.shaper,
                                                    layout->RefreshTextures(slot, *raw),
                                                    ui::ToolTipTextSize(*raw));
                    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator, allocator);
                    if (!label || !tip) {
                        return Result<SharedPtr<ui::Element>>::Failure(!label ? label.Error()
                                                                              : tip.Error());
                    }

                    auto constructed = tip.Value()->Construct({.text = label.Value()});
                    return constructed
                               ? Result<SharedPtr<ui::Element>>::Success(tip.Value())
                               : Result<SharedPtr<ui::Element>>::Failure(constructed.Error());
                }),
            Text(TexturesToolTipText));
    }

    if (!built) {
        return ComboResult::Failure(built.Error());
    }

    (void)RefreshTextures(slot, *combo);
    return ComboResult::Success(combo);
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeTexturesMenu(ui::ComboButton& combo,
                                                                   uint32 slot) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, combo, rowUi_.shaper, combo);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    Array<UsedTexture> textures(allocator_);
    if (auto read = ReadUsedTextures(SlotMaterials(slot).material, textures); !read) {
        Warn("list the textures of a slot material", read.Error());
    }

    ui::MenuBuilder menu(context.Value(), &combo);
    for (const UsedTexture& texture : textures) {
        menu.AddEntry(Text::FromValue(texture.name.View()),
                      {.execute = Delegate<void()>::CreateLambda(
                           [weak = WeakFromThis(), id = texture.id]() noexcept {
                               if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                                   layout->BrowseTexture(id);
                               }
                           }),
                       .toolTip = Text(BrowseTextureToolTipText)});
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

void MeshDetailsLayout::BrowseTexture(AssetId texture) noexcept {
    if (!started_) {
        return;
    }

    const auto shown = assets_.browsing != nullptr ? assets_.browsing->ShowAsset(texture)
                                                   : Result<void>::Failure(ErrorCode::NotReady);
    if (!shown) {
        Warn("show a texture in the Asset Browser", shown.Error());
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
