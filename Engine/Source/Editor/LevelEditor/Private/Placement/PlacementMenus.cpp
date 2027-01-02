#include "PlacementMenus.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "../Outliner/OutlinerMenus.h"
#include "../Viewport/LevelViewportMenus.h"
#include "../Viewport/LevelViewportFocus.h"
#include "../Viewport/LevelViewportTracker.h"
#include "PlacementAsset.h"
#include "PlacementCatalog.h"
#include "PlacementRecent.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorFramework/Style/BasicShapes.h>
#include <EditorViewport/EditorViewportSnap.h>
#include <LevelEditor/LevelEditorIds.h>
#include <LevelEditor/PlacementUserSettings.generated.h>
#include <Localization/Loc.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

// 묶음 제목·하위 메뉴 글이다(UE PlacementModeModule "Place Actors"·"Recent").
constexpr TextLiteral PlacementPlaceActorsHeading =
    Loc("LevelEditor.Placement.PlaceActors", "Place Actors");
constexpr TextLiteral PlacementRecentHeading = Loc("LevelEditor.Placement.Recent", "Recent");
constexpr TextLiteral PlacementOutlinerSubMenu =
    Loc("LevelEditor.Placement.PlaceActor", "Place Actor");
constexpr TextLiteral PlacementOutlinerToolTip =
    Loc("LevelEditor.Placement.PlaceActorToolTip", "Templates for adding a new actor to the world");
constexpr ui::VectorImageKey PlacementPlaceActorsIcon =
    ui::VectorImageKey::FromPath("Actors/PlaceActors");
// 꺼진 항목 툴팁이다(STD186).
constexpr TextLiteral PlacementNoLevelToolTip =
    Loc("LevelEditor.Placement.NoLevel", "Open a level to place actors.");
constexpr TextLiteral PlacementTryoutToolTip =
    Loc("LevelEditor.Placement.Tryout", "Stop the tryout to place actors.");

// 메뉴 분류 하위 메뉴다(UE Place Actors 분류 순서·글).
struct PlacementMenuCategory {
    PlacementCategory category;
    TextLiteral label;
};

// 기본 도형을 쓸 루트 필드다(StaticMeshActor의 StaticMeshComponent).
constexpr StringView PlacementStaticMeshField = "staticMesh";

constexpr PlacementMenuCategory PlacementMenuCategories[] = {
    {PlacementCategory::Basic, Loc("LevelEditor.Placement.Basic", "Basic")},
    {PlacementCategory::Lights, Loc("LevelEditor.Placement.Lights", "Lights")},
    {PlacementCategory::Shapes, Loc("LevelEditor.Placement.Shapes", "Shapes")},
    {PlacementCategory::VisualEffects,
     Loc("LevelEditor.Placement.VisualEffects", "Visual Effects")},
    {PlacementCategory::Volumes, Loc("LevelEditor.Placement.Volumes", "Volumes")},
    {PlacementCategory::All, Loc("LevelEditor.Placement.All", "All")}};

// 채우기 문맥의 레벨 편집 메뉴 문맥이다(없거나 타입 등록부가 없으면 Warning 뒤 null — 묶음이
// 빈다).
const LevelEditorMenuContext* FindPlacementMenuContext(const MenuFillContext& fill,
                                                       StringView section) noexcept {
    const LevelEditorMenuContext* context = fill.Find<LevelEditorMenuContext>();
    if (context == nullptr || context->types == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The placement menu section '{Section}' has no level editor context or type "
                     "registry; it stays empty",
                     section);
        return nullptr;
    }

    return context;
}

// type의 도구 이름이다(label 바탕·Recent 이름).
Result<void> PlacementMenuToolName(TypeRegistry& types, TypeId type, String& out) noexcept {
    auto lease = types.Acquire(type);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const TypeSchema& schema = lease.Value().Schema();
    return out.TryAssign(StringView(schema.toolName.Data(), schema.toolName.Size()));
}

// 항목 툴팁이다(채울 때 정한다 — 꺼진 이유가 먼저, 켜졌으면 도움말·없으면 표시 이름).
Text PlacementItemToolTip(const LevelEditorMenuContext& context,
                          const PlacementItem& item) noexcept {
    if (context.levels == nullptr || !context.levels->IsOpen()) {
        return Text(PlacementNoLevelToolTip);
    }

    if (context.tryout != nullptr && context.tryout->IsTryoutInProgress()) {
        return Text(PlacementTryoutToolTip);
    }

    return item.help.IsEmpty() ? item.displayName.Clone() : item.help.Clone();
}

// 배치가 쓰는 편집 대상·지금 revision·Tryout 상태다.
struct PlacementEditTarget {
    OutlinerEditTarget target{};
    uint64 revision = 0;
    bool tryout = false;
};

PlacementEditTarget MakePlacementEditTarget(Allocator& allocator,
                                            const LevelEditorMenuContext& context) noexcept {
    PlacementEditTarget edit;
    if (context.levels != nullptr) {
        edit.target = MakeOutlinerLevelTarget(allocator, *context.levels);
        if (const WorldDocument* document = context.levels->Document()) {
            edit.revision = document->Revision();
        }
    }

    edit.tryout = context.tryout != nullptr && context.tryout->IsTryoutInProgress();
    return edit;
}

// 논리 경로의 마지막 이름이다(`/Engine/BasicShapes/Cube` → `Cube` — 놓은 Actor label 바탕, UE
// UActorFactoryBasicShape의 메시 이름).
StringView PlacementAssetName(StringView path) noexcept {
    usize start = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '/') {
            start = index + 1;
        }
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

} // namespace

PlacementMenus::PlacementMenus(Allocator& allocator) noexcept
    : allocator_(allocator), leftOut_(allocator), preferences_(allocator) {
}

Result<void> PlacementMenus::Register(MenuRegistry& registry,
                                      const MenuOwnerToken& owner) noexcept {
    PlacementMenus* self = this;
    auto added = registry.AddDynamicSection(
        owner, ShellAddQuickMenuName,
        {.name = ShellAddPlaceActorsSection, .heading = Text(PlacementPlaceActorsHeading)},
        {.menu = MenuDynamicFill::CreateLambda(
             [self](ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
                 return self->FillPlaceActors(menu, fill);
             })});
    if (added) {
        added = registry.AddDynamicSection(
            owner, ShellAddQuickMenuName,
            {.name = ShellAddRecentSection, .heading = Text(PlacementRecentHeading)},
            {.menu = MenuDynamicFill::CreateLambda(
                 [self](ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
                     return self->FillRecent(menu, fill);
                 })});
    }

    // Outliner 문맥 메뉴의 Asset Options 묶음에 든다(UE FillAddReplaceContextMenuSections).
    if (added) {
        added = registry.AddDynamicSection(
            owner, OutlinerPlaceActorsMenuName, {.name = OutlinerPlaceActorsEntry},
            {.menu = MenuDynamicFill::CreateLambda(
                 [self](ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
                     return self->FillOutliner(menu, fill);
                 })});
    }

    // Outliner와 viewport의 메뉴가 같은 하위 메뉴를 연다(UE FillAddReplaceContextMenuSections).
    struct Host {
        StringView menu;
        StringView section;
    };
    const Host hosts[] = {
        {OutlinerContextMenuName, OutlinerActorAssetSection},
        {LevelEditorActorMenuName, LevelViewportMenuAssetSection},
        {LevelEditorEmptySelectionMenuName, LevelViewportMenuGeneralSection},
    };
    for (const Host& host : hosts) {
        if (added) {
            added = registry.AddEntry(owner, host.menu, host.section,
                                      {.kind = MenuEntryKind::SubMenu,
                                       .name = OutlinerPlaceActorsEntry,
                                       .label = Text(PlacementOutlinerSubMenu),
                                       .action = {.icon = PlacementPlaceActorsIcon,
                                                  .toolTip = Text(PlacementOutlinerToolTip)},
                                       .subMenu = OutlinerPlaceActorsMenuName});
        }
    }

    return added;
}

bool PlacementMenus::CanPlace(const LevelEditorMenuContext& context) noexcept {
    return context.levels != nullptr && context.levels->IsOpen() &&
           (context.tryout == nullptr || !context.tryout->IsTryoutInProgress());
}

CommandResult PlacementMenus::PlaceActor(Allocator& allocator,
                                         const LevelEditorMenuContext& context, TypeId type,
                                         const Vec3d& location) noexcept {
    String typeName(allocator);
    return PlaceNamed(allocator, context, type, location, typeName);
}

Vec3d PlacementMenus::PlacementLocation() const noexcept {
    if (viewports_ == nullptr) {
        return Vec3d::Zero();
    }

    // 지금 viewport가 없으면(패널이 닫혔다) 원점이다(37.7절 10·11 — viewport 전과 같다).
    const Optional<EditorViewportCamera> camera = viewports_->CurrentCamera();
    return camera.HasValue() ? SnapToGrid(LevelViewportPlacementLocation(camera.Value()),
                                          viewports_->CurrentLocationGrid())
                             : Vec3d::Zero();
}

CommandResult PlacementMenus::PlaceNamed(Allocator& allocator,
                                         const LevelEditorMenuContext& context, TypeId type,
                                         const Vec3d& location, String& typeName) noexcept {
    typeName.Clear();
    if (context.types == nullptr) {
        Log::Warning(LogLevelEditor, "Placing an actor needs the type registry");
    } else if (auto named = PlacementMenuToolName(*context.types, type, typeName); !named) {
        Log::Warning(LogLevelEditor, "The type of the actor to place could not be read ({Error})",
                     ErrorCodeName(named.Error()));
        typeName.Clear();
    }

    const PlacementEditTarget edit = MakePlacementEditTarget(allocator, context);
    return OutlinerActions::PlaceActor(edit.target, edit.revision, type, typeName.View(), location,
                                       edit.tryout);
}

CommandResult PlacementMenus::PlaceAsset(Allocator& allocator,
                                         const LevelEditorMenuContext& context, TypeId type,
                                         StringView assetPath, const Vec3d& location) noexcept {
    AssetId asset{};
    if (context.assets == nullptr || !context.assets->IsOpen()) {
        Log::Warning(LogLevelEditor,
                     "Placing '{Path}' needs the open asset session; nothing is placed", assetPath);
    } else if (auto parsed = ParseLogicalPath(allocator, assetPath); !parsed) {
        Log::Warning(LogLevelEditor,
                     "'{Path}' is not a logical asset path ({Error}); nothing is placed", assetPath,
                     ErrorCodeName(parsed.Error()));
    } else if (auto entry = context.assets->Service().Index().FindByPath(parsed.Value()); !entry) {
        // 엔진 콘텐츠가 없다(빈 StaticMeshActor로 조용히 바꾸지 않는다 — 36.3절 24).
        Log::Warning(LogLevelEditor,
                     "The asset '{Path}' is not in the asset index ({Error}); nothing is placed",
                     assetPath, ErrorCodeName(entry.Error()));
    } else {
        asset = entry.Value()->id;
    }

    const PlacementEditTarget edit = MakePlacementEditTarget(allocator, context);
    const OutlinerAssetPlacement items[] = {{.actor = type,
                                             .rootField = PlacementStaticMeshField,
                                             .labelBase = PlacementAssetName(assetPath),
                                             .asset = asset}};
    return OutlinerActions::PlaceAssetActors(edit.target, edit.revision, items, location,
                                             edit.tryout);
}

CommandResult PlacementMenus::PlaceAsset(Allocator& allocator,
                                         const LevelEditorMenuContext& context, AssetId id,
                                         const Vec3d& location) noexcept {
    PlacementAsset asset(allocator);
    const Result<void> found = FindPlacementAsset(context, id, asset);
    if (!found) {
        Log::Warning(LogLevelEditor,
                     "The asset {Asset} cannot be placed in a level ({Error}); nothing is placed",
                     id.value, ErrorCodeName(found.Error()));
    }

    const PlacementEditTarget edit = MakePlacementEditTarget(allocator, context);
    const OutlinerAssetPlacement items[] = {{.actor = asset.actor,
                                             .rootField = asset.rootField,
                                             .isActorField = asset.isActorField,
                                             .labelBase = asset.Name(),
                                             .asset = found ? id : AssetId{}}};
    return OutlinerActions::PlaceAssetActors(edit.target, edit.revision, items, location,
                                             edit.tryout);
}

Result<void> PlacementMenus::FillPlaceActors(ui::MenuBuilder& menu,
                                             const MenuFillContext& fill) noexcept {
    const LevelEditorMenuContext* context =
        FindPlacementMenuContext(fill, ShellAddPlaceActorsSection);
    return context != nullptr ? FillCategories(menu, *context) : Result<void>::Success();
}

Result<void> PlacementMenus::FillRecent(ui::MenuBuilder& menu,
                                        const MenuFillContext& fill) noexcept {
    const LevelEditorMenuContext* context = FindPlacementMenuContext(fill, ShellAddRecentSection);
    if (context == nullptr) {
        return Result<void>::Success();
    }

    Array<PlacementItem> items(allocator_);
    if (auto collected = RecentItems(*context, items); !collected) {
        return collected;
    }

    // 앞 다섯만 바로 둔다(UE GenerateQuickCreateSection(RecentName, InMenu, 5)).
    const usize shown =
        items.Size() < PlacementRecentVisible ? items.Size() : PlacementRecentVisible;
    return AddItems(menu, *context, items.View().Slice(0, shown));
}

Result<void> PlacementMenus::RecentItems(const LevelEditorMenuContext& context,
                                         Array<PlacementItem>& out) noexcept {
    out.Clear();
    if (context.types == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<String> names(allocator_);
    if (auto read = ReadRecent(context, names); !read) {
        return read;
    }

    Array<StringView> views(allocator_);
    for (const String& name : names) {
        if (auto pushed = views.TryPushBack(name.View()); !pushed) {
            return pushed;
        }
    }

    PlacementCatalog catalog(allocator_, *context.types, leftOut_);
    // 목록은 이 함수 안에서만 산다(문맥을 가리켜도 된다).
    catalog.SetAssetFinder(
        PlacementAssetFinder::CreateLambda([&context](AssetId id, PlacementAsset& found) noexcept {
            return FindPlacementAsset(context, id, found);
        }));
    return catalog.Collect(PlacementCategory::Recent, views.View(), out);
}

Result<void> PlacementMenus::FillOutliner(ui::MenuBuilder& menu,
                                          const MenuFillContext& fill) noexcept {
    const LevelEditorMenuContext* context =
        FindPlacementMenuContext(fill, OutlinerPlaceActorsEntry);
    return context != nullptr ? FillCategories(menu, *context) : Result<void>::Success();
}

Result<void> PlacementMenus::FillCategories(ui::MenuBuilder& menu,
                                            const LevelEditorMenuContext& context) noexcept {
    PlacementCatalog catalog(allocator_, *context.types, leftOut_);
    Array<PlacementItem> items(allocator_);
    PlacementMenus* self = this;
    for (const PlacementMenuCategory& entry : PlacementMenuCategories) {
        if (auto collected = catalog.Collect(entry.category, {}, items); !collected) {
            return collected;
        }

        // 항목이 없는 분류는 두지 않는다(36.3절 17 — 지금은 Shapes).
        if (items.IsEmpty()) {
            continue;
        }

        // 쥐는 값이 inline 한도에 꼭 맞는다 — 문맥이 커져도 되게 allocator에 만든다.
        const LevelEditorMenuContext captured = context;
        const PlacementCategory category = entry.category;
        auto fill = ui::MenuFill::TryCreateLambda(
            allocator_, [self, captured, category](ui::MenuBuilder& sub) noexcept {
                return self->FillCategory(sub, captured, category);
            });
        if (!fill) {
            return Result<void>::Failure(fill.Error());
        }

        menu.AddSubMenu(Text(entry.label), Move(fill.Value()));
    }

    return Result<void>::Success();
}

Result<void> PlacementMenus::FillCategory(ui::MenuBuilder& menu,
                                          const LevelEditorMenuContext& context,
                                          PlacementCategory category) noexcept {
    // 하위 메뉴는 열 때 목록을 다시 모은다(UE GenerateCategorySubMenu).
    PlacementCatalog catalog(allocator_, *context.types, leftOut_);
    Array<PlacementItem> items(allocator_);
    if (auto collected = catalog.Collect(category, {}, items); !collected) {
        return collected;
    }

    return AddItems(menu, context, items.View());
}

Result<void> PlacementMenus::AddItems(ui::MenuBuilder& menu, const LevelEditorMenuContext& context,
                                      Span<const PlacementItem> items) noexcept {
    PlacementMenus* self = this;
    for (const PlacementItem& item : items) {
        const LevelEditorMenuContext captured = context;
        const TypeId type = item.type;
        // 도형 경로는 배치 목록 표의 정적 문자열이다(늘 산다).
        const StringView asset = item.asset;
        const AssetId assetId = item.assetId;
        // 모듈 객체·문맥 값·타입 id는 inline 한도를 넘는다 — allocator에 만든다.
        auto execute = Delegate<void()>::TryCreateLambda(
            allocator_, [self, captured, type, asset, assetId]() noexcept {
                self->PlaceFromMenu(captured, type, asset, assetId);
            });
        if (!execute) {
            return Result<void>::Failure(execute.Error());
        }

        auto canExecute = Delegate<bool()>::TryCreateLambda(
            allocator_, [captured]() noexcept { return CanPlace(captured); });
        if (!canExecute) {
            return Result<void>::Failure(canExecute.Error());
        }

        menu.AddEntry(item.displayName.Clone(),
                      ui::MenuAction{.execute = Move(execute.Value()),
                                     .canExecute = Move(canExecute.Value()),
                                     .icon = item.icon,
                                     .toolTip = PlacementItemToolTip(context, item)});
    }

    return Result<void>::Success();
}

void PlacementMenus::PlaceFromMenu(const LevelEditorMenuContext& context, TypeId type,
                                   StringView asset, AssetId assetId) noexcept {
    String typeName(allocator_);
    const Vec3d location =
        context.location.HasValue()
            ? SnapToGrid(context.location.Value(),
                         viewports_ != nullptr ? viewports_->CurrentLocationGrid() : 0.0)
            : PlacementLocation();
    const CommandResult placed =
        !assetId.IsNull()  ? PlaceAsset(allocator_, context, assetId, location)
        : !asset.IsEmpty() ? PlaceAsset(allocator_, context, type, asset, location)
                           : PlaceNamed(allocator_, context, type, location, typeName);
    if (!placed.IsSuccess()) {
        // UE도 배치 실패는 로그만 남긴다(대화상자 없음 — 36.3절 17).
        Log::Warning(LogLevelEditor, "The actor could not be placed ({Status}, {Issue}, {Error})",
                     CommandStatusName(placed.status), CommandIssueName(placed.issue),
                     ErrorCodeName(placed.error));
        return;
    }

    if (!assetId.IsNull()) {
        RememberDroppedAssets(context, Span<const AssetId>(&assetId, 1));
        return;
    }

    // 도형 항목은 경로를 적는다(36.3절 24 — `/`로 시작해 타입 이름과 겹치지 않는다). 타입 이름을
    // 읽지 못했으면 PlaceNamed가 이미 알렸다(최근 목록에 넣지 않는다).
    const StringView name = asset.IsEmpty() ? typeName.View() : asset;
    if (!name.IsEmpty()) {
        RememberPlaced(context, Span<const StringView>(&name, 1));
    }
}

void PlacementMenus::RememberDroppedAssets(const LevelEditorMenuContext& context,
                                           Span<const AssetId> assets) noexcept {
    Array<String> names(allocator_);
    Array<StringView> views(allocator_);
    Result<void> made = names.TryReserve(assets.Size());
    for (usize index = 0; made && index < assets.Size(); ++index) {
        // 기본 도형은 Shapes 항목과 같은 이름이다(끌어 놓아도 메뉴로 놓아도 한 항목).
        PlacementAsset asset(allocator_);
        const BasicShape* shape = FindPlacementAsset(context, assets[index], asset)
                                      ? BasicShapes::Find(asset.path.View())
                                      : nullptr;
        if (shape != nullptr) {
            made = views.TryPushBack(shape->path);
            continue;
        }

        String name(allocator_);
        made = MakePlacementAssetName(assets[index], name);
        if (made) {
            made = names.TryPushBack(Move(name));
        }

        // names는 미리 잡아 두어 자리를 옮기지 않는다.
        if (made) {
            made = views.TryPushBack(names[names.Size() - 1].View());
        }
    }

    if (!made) {
        Log::Warning(LogLevelEditor,
                     "The dropped assets could not be added to the recently placed list ({Error})",
                     ErrorCodeName(made.Error()));
        return;
    }

    RememberPlaced(context, views.View());
}

void PlacementMenus::RememberPlaced(const LevelEditorMenuContext& context,
                                    Span<const StringView> placed) noexcept {
    const bool attached = AttachSettings(context);
    PlacementRecent recent(allocator_);
    Array<StringView> names(allocator_);
    Result<void> updated = Result<void>::Success();
    for (const String& name : preferences_.Values().recentlyPlaced) {
        updated = names.TryPushBack(name.View());
        if (!updated) {
            break;
        }
    }

    if (updated) {
        updated = recent.Assign(names.View());
    }

    for (usize index = 0; updated && index < placed.Size(); ++index) {
        updated = recent.Push(placed[index]);
    }

    // names는 recent가 가진 이름을 본다(설정 값을 바꾸기 전에 옮긴다).
    if (updated) {
        updated = recent.Names(names);
    }

    if (updated) {
        updated = preferences_.SetRecent(names.View());
    }

    if (!updated) {
        Log::Warning(LogLevelEditor, "The recently placed list could not be updated ({Error})",
                     ErrorCodeName(updated.Error()));
    }

    if (attached) {
        preferences_.Release();
    }
}

Result<void> PlacementMenus::ReadRecent(const LevelEditorMenuContext& context,
                                        Array<String>& out) noexcept {
    const bool attached = AttachSettings(context);
    Result<void> copied = Result<void>::Success();
    for (const String& name : preferences_.Values().recentlyPlaced) {
        String copy(allocator_);
        copied = copy.TryAssign(name.View());
        if (copied) {
            copied = out.TryPushBack(Move(copy));
        }

        if (!copied) {
            break;
        }
    }

    if (attached) {
        preferences_.Release();
    }

    return copied;
}

bool PlacementMenus::AttachSettings(const LevelEditorMenuContext& context) noexcept {
    if (context.settings == nullptr) {
        if (!settingsMissingNoted_) {
            settingsMissingNoted_ = true;
            Log::Info(LogLevelEditor,
                      "The placement menus have no settings; the recently placed list stays in "
                      "memory");
        }

        return false;
    }

    if (settingsUnavailable_) {
        return false;
    }

    // 붙이기 실패는 PlacementPreferences가 알린다 — 메뉴를 열 때마다 되풀이하지 않게 그 뒤로는
    // 메모리 값만 쓴다.
    auto attached = preferences_.Attach(*context.settings, platform::PhysicalFileSystem());
    if (!attached) {
        settingsUnavailable_ = true;
        Log::Info(LogLevelEditor,
                  "The placement menus keep the recently placed list in memory from now on "
                  "({Error})",
                  ErrorCodeName(attached.Error()));
        return false;
    }

    return true;
}

} // namespace rocks::editor
