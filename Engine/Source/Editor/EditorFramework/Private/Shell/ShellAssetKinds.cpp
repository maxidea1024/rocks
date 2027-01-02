#include "ShellAssetKinds.h"

#include <EditorFramework/Shell/AssetCreateSections.h>
#include "ShellAssetEditing.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetCreationDesc.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Object/EditObjects.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr ui::VectorImageKey KindIcon(const char* name) noexcept {
    return ui::VectorImageKey::FromPath(name);
}

constexpr ShellAssetClassPick AbilityClassPick{
    .field = "ability",
    .title = Loc("AssetKind.PickAbilityClass", "Pick Ability Class",
                 {.note = "Title of the dialog that asks for the class of a new ability "
                          "definition."}),
    .defaultName = "NewAbilityDefinition"};

// 도구 이름 → 종류다(표시 이름은 UE 클래스 표시 이름을 따르고 Rocks 고유 형식은 Rocks 이름 — 색은
// 견본 Content Browser 형식 색과 같다). 같은 아이콘을 쓰는 형식이 여럿일 수 있다. Material·
// MaterialFunction·MaterialInstance·MaterialFunctionInstance는 EditorMaterial 모듈이,
// StaticMesh·SkeletalMesh는 EditorMesh 모듈이, 텍스처 다섯은 EditorTexture 모듈이,
// Font·FontFace는 EditorFont 모듈이, 입력 액션·컨텍스트·진동은 EditorInputActions 모듈이, 지형
// layer info는 TerrainEditor 모듈이 등록한다(Docs/Design/MaterialEditor 5.8절·MeshEditor 6.4절·
// TextureEditor 7.3절·RocksStrata 33.12절 16 — 테이블에 두면 그 등록이 AlreadyExists다, STD148).
constexpr ShellAssetKindRow ShellAssetKindTable[] = {
    {"MaterialAggregate", Loc("AssetKind.MaterialAggregate", "Material Aggregate"),
     KindIcon("AssetBrowser/Material"), ui::ThemeSlot::AccentGreen, AssetCategory::Material, true},
    {"ParameterCollection", Loc("AssetKind.ParameterCollection", "Material Parameter Collection"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material, true},
    {"SubsurfaceProfile", Loc("AssetKind.SubsurfaceProfile", "Subsurface Profile"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material, true,
     &asset_create_sections::Profiles},
    {"SpecularProfile", Loc("AssetKind.SpecularProfile", "Specular Profile"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material, true,
     &asset_create_sections::Profiles},
    {"ToonProfile", Loc("AssetKind.ToonProfile", "Toon Profile"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material, true,
     &asset_create_sections::Profiles},
    // 값만 있는 에셋이라 텍스처 편집기 대신 일반 에셋 창으로 연다.
    {"RuntimeVirtualTexture", Loc("AssetKind.RuntimeVirtualTexture", "Runtime Virtual Texture"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentRed, AssetCategory::Texture, true,
     &asset_create_sections::VirtualTexture},
    {"Skeleton", Loc("AssetKind.Skeleton", "Skeleton"), KindIcon("AssetBrowser/Skeleton"),
     ui::ThemeSlot::AccentPink, AssetCategory::Animation},
    {"AnimationClip", Loc("AssetKind.AnimationClip", "Animation Clip"),
     KindIcon("AssetBrowser/AnimationClip"), ui::ThemeSlot::AccentPink, AssetCategory::Animation},
    {"PrefabAsset", Loc("AssetKind.PrefabAsset", "Prefab"), KindIcon("AssetBrowser/Prefab"),
     ui::ThemeSlot::AccentBlue, AssetCategory::Basic},
    {"FloatCurveAsset", Loc("AssetKind.FloatCurveAsset", "Float Curve"),
     KindIcon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow, AssetCategory::Data, false,
     &asset_create_sections::Curve},
    {"VectorCurveAsset", Loc("AssetKind.VectorCurveAsset", "Vector Curve"),
     KindIcon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow, AssetCategory::Data, false,
     &asset_create_sections::Curve},
    {"ColorCurveAsset", Loc("AssetKind.ColorCurveAsset", "Color Curve"),
     KindIcon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow, AssetCategory::Data, false,
     &asset_create_sections::Curve},
    {"CurveTableAsset", Loc("AssetKind.CurveTableAsset", "Curve Table"),
     KindIcon("AssetBrowser/DataTable"), ui::ThemeSlot::AccentYellow, AssetCategory::Data, false,
     &asset_create_sections::Curve},
    // 커브를 한 줄씩 담는 텍스처다(UE Curve Atlas). 너비와 그림은 타입 hook이 채운다.
    {"ColorCurveAtlas", Loc("AssetKind.ColorCurveAtlas", "Color Curve Atlas"),
     KindIcon("AssetBrowser/CurveAtlas"), ui::ThemeSlot::AccentYellow, AssetCategory::Data, true,
     &asset_create_sections::Curve},
    // 화면 터치 조작이다(UE "Touch Interface Setup" — 편집기 없이 일반 에셋 창으로 연다).
    {"TouchControlsAsset", Loc("AssetKind.TouchControlsAsset", "Touch Controls"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentYellow, AssetCategory::Input, true,
     &asset_create_sections::Touchscreen},
    {"PhysicalMaterial", Loc("AssetKind.PhysicalMaterial", "Physical Material"),
     KindIcon("AssetBrowser/PhysicsAsset"), ui::ThemeSlot::AccentBlue, AssetCategory::Physics, true,
     &asset_create_sections::PhysicalMaterial},
    // 색마다 다른 물리 재질을 주는 그림이다(UE UPhysicalMaterialMask — 빈 채로 만들고 에셋 메뉴의
    // "Import..."로 그림을 넣는다, Docs/Design/PhysicsModule 14.12절).
    {"PhysicalMaterialMask", Loc("AssetKind.PhysicalMaterialMask", "Physical Material Mask"),
     KindIcon("AssetBrowser/PhysicsAsset"), ui::ThemeSlot::AccentBlue, AssetCategory::Physics, true,
     &asset_create_sections::PhysicalMaterial},
    // 스킨 메시의 몸과 관절이다(UE UPhysicsAsset). 전용 편집기가 생기기 전까지 일반 에셋 창으로
    // 연다.
    {"PhysicsAsset", Loc("AssetKind.PhysicsAsset", "Physics Asset"),
     KindIcon("AssetBrowser/PhysicsAsset"), ui::ThemeSlot::AccentOrange, AssetCategory::Physics,
     false, &asset_create_sections::PhysicalMaterial},
    {"WidgetAsset", Loc("AssetKind.WidgetAsset", "Widget"), KindIcon("AssetBrowser/WidgetAsset"),
     ui::ThemeSlot::AccentBlue, AssetCategory::UI},
    {"TerrainGrassType", Loc("AssetKind.TerrainGrassType", "Terrain Grass Type"),
     KindIcon("AssetBrowser/Landscape"), ui::ThemeSlot::AccentBlue, AssetCategory::Foliage, true},
    // 레벨의 층이다(UE Data Layer·HLOD Layer).
    {"WorldLayerAsset", Loc("AssetKind.WorldLayerAsset", "World Layer"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentBlue, AssetCategory::World, true,
     &asset_create_sections::World},
    {"HlodLayerAsset", Loc("AssetKind.HlodLayerAsset", "HLOD Layer"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentBlue, AssetCategory::World, true,
     &asset_create_sections::World},
    {"InputIconSet", Loc("AssetKind.InputIconSet", "Input Icon Set"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentYellow, AssetCategory::Input, true},
    {"RichTextStyleSheet", Loc("AssetKind.RichTextStyleSheet", "Rich Text Style Sheet"),
     KindIcon("AssetBrowser/DataTable"), ui::ThemeSlot::AccentBlue, AssetCategory::UI, true},
    {"AbilityInputMap", Loc("AssetKind.AbilityInputMap", "Ability Input Map"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Gameplay, true,
     &asset_create_sections::Other},
    {"AbilityKit", Loc("AssetKind.AbilityKit", "Ability Kit"), KindIcon("AssetBrowser/DataAsset"),
     ui::ThemeSlot::AccentGreen, AssetCategory::Gameplay, true, &asset_create_sections::Other},
    {"AbilityDefinition", Loc("AssetKind.AbilityDefinition", "Ability Definition"),
     KindIcon("AssetBrowser/Ability"), ui::ThemeSlot::AccentGreen, AssetCategory::Gameplay, false,
     &asset_create_sections::Other, &AbilityClassPick},
    // 자기 Actor key는 타입 hook이 넣는다.
    {"BlackboardData", Loc("AssetKind.BlackboardData", "Blackboard"),
     KindIcon("AssetBrowser/Blackboard"), ui::ThemeSlot::AccentPurple, AssetCategory::AI, true,
     &asset_create_sections::Npc},
    // UE UIKRetargeter처럼 빈 채로 만들고 rig 둘은 에셋 창에서 고른다.
    {"PoseRetarget", Loc("AssetKind.PoseRetarget", "Pose Retarget"),
     KindIcon("AssetBrowser/PoseRetarget"), ui::ThemeSlot::AccentPink, AssetCategory::Animation,
     true},
};

constexpr TextLiteral KindCreateFailedText =
    Loc("AssetKind.CreateFailed", "{Name} could not be created");

// 만들지 못한 것을 알린다.
void NotifyKindCreateFailed(Allocator& allocator, ShellAssetEditing& editing, Text&& name,
                            ErrorCode error) noexcept {
    EditorNotifications* const notifications = editing.Notifications();
    if (notifications == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator);
    info.text = Text::Format(KindCreateFailedText, {{"Name", Move(name)}});
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications->AddShowLogLink(info);
    (void)notifications->Add(Move(info));
}

// 기본값 객체를 init으로 채워 새 에셋을 만든다(33.12절 13). init이 비면 기본값 그대로다.
Result<AssetId> CreateKindAsset(Allocator& allocator, ShellAssetEditing& editing,
                                const AssetCreateArgs& args,
                                const AssetCreateInitializer& init) noexcept {
    AssetOperationReport report(allocator);
    const Result<void> created =
        editing.Assets().CreateAsset(args.path, args.type, init, report, args.choice);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogEditorFramework, "'{Path}' could not be created ({Error}, {Diagnostic})",
               args.path, ErrorCodeName(created.Error()),
               AssetDiagnosticName(report.diagnostic.code));
    NotifyKindCreateFailed(allocator, editing, Text::FromValue(args.path), created.Error());
    return Result<AssetId>::Failure(created.Error());
}

// 새 에셋의 클래스 필드에 고른 클래스를 쓴다.
Result<void> WritePickedClass(Allocator& allocator, StringView field, TypeId picked,
                              const AssetCreateInitArgs& args) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    PropertyPathBuffer path;
    if (!ParsePropertyPath(registry, access, args.object, field, path)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    FieldValue value(allocator);
    value.kind = ValueKind::ClassReference;
    value.guid = picked;
    const ObjectHandle targets[] = {args.object};
    auto edited = EditField(registry, access, targets, path.View(), value,
                            EditChangeKind::Committed, EditOrigin::Tool);
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    return edited.Value().failed == 0 ? Result<void>::Success()
                                      : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 클래스를 고르고 이름을 짓는 동안 기억하는 것이다.
struct ClassPickRequest {
    ClassPickRequest(Allocator& memory, ShellAssetEditing& assets, ShellAssetBrowsing& shown,
                     const ShellAssetKindRow& kind, TypeId made,
                     const WeakPtr<AssetBrowsingToken>& token) noexcept
        : allocator(memory), editing(assets), browsing(shown), row(kind), type(made),
          folder(memory), pending(token) {
    }

    Allocator& allocator;
    ShellAssetEditing& editing;
    ShellAssetBrowsing& browsing;
    const ShellAssetKindRow& row;
    TypeId type;
    String folder;
    WeakPtr<AssetBrowsingToken> pending;
};

// 고른 클래스로 이름 짓기를 시작한다.
void BeginNamingWithClass(const SharedPtr<ClassPickRequest>& request, TypeId picked) noexcept {
    const SharedPtr<AssetBrowsingToken> pending = request->pending.Lock();
    if (!pending) {
        Log::Warning(LogEditorFramework, "{Name} is not created because the shell is closing",
                     request->row.classPick->defaultName);
        return;
    }

    auto begun = request->browsing.BeginCreate(
        {.folder = request->folder.View(),
         .name = request->row.classPick->defaultName,
         .type = request->type,
         .create =
             AssetCreator::CreateLambda([request, picked](const AssetCreateArgs& args) noexcept {
                 return CreateKindAsset(
                     request->allocator, request->editing, args,
                     AssetCreateInitializer::CreateLambda(
                         [request, picked](const AssetCreateInitArgs& made) noexcept {
                             return WritePickedClass(request->allocator,
                                                     request->row.classPick->field, picked, made);
                         }));
             })});
    if (!begun) {
        Log::Error(LogEditorFramework, "{Name} could not be named in {Folder} ({Error})",
                   request->row.classPick->defaultName, request->folder.View(),
                   ErrorCodeName(begun.Error()));
        NotifyKindCreateFailed(request->allocator, request->editing, Text(request->row.displayName),
                               begun.Error());
        return;
    }

    *pending = Move(begun.Value());
}

// 클래스 고르기 창을 연다.
void BeginClassPick(const SharedPtr<ClassPickRequest>& request, const ui::Element& owner,
                    TypeId base) noexcept {
    const SharedPtr<AssetBrowsingToken> pending = request->pending.Lock();
    if (!pending) {
        return;
    }

    auto picking = request->browsing.OpenClassPicker(
        owner, {.title = Text(request->row.classPick->title), .base = base},
        ClassPickerDialog::PickedCallback::CreateLambda(
            [request](TypeId picked) noexcept { BeginNamingWithClass(request, picked); }));
    if (!picking) {
        Log::Error(LogEditorFramework, "The class picker of {Name} could not be opened ({Error})",
                   request->row.toolName, ErrorCodeName(picking.Error()));
        NotifyKindCreateFailed(request->allocator, request->editing, Text(request->row.displayName),
                               picking.Error());
        return;
    }

    *pending = Move(picking.Value());
}

} // namespace

Span<const ShellAssetKindRow> ShellAssetKindRows() noexcept {
    return Span<const ShellAssetKindRow>(ShellAssetKindTable);
}

ShellAssetKinds::ShellAssetKinds(Allocator& allocator) noexcept
    : allocator_(allocator), tokens_(allocator), creations_(allocator) {
}

Result<void> ShellAssetKinds::Register(AssetKindRegistry& kinds, TypeRegistry& types,
                                       ShellAssetEditing* editing) noexcept {
    if (registered_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto reserved = tokens_.TryReserve(ShellAssetKindRows().Size()); !reserved) {
        return reserved;
    }

    if (editing != nullptr) {
        auto pending = SharedPtr<AssetBrowsingToken>::TryMake(allocator_);
        if (!pending) {
            return Result<void>::Failure(pending.Error());
        }

        pending_ = Move(pending.Value());
    }

    // 셸 타입 세션에 없는 형식 이름이다(", "로 잇는다).
    String missing(allocator_);
    usize missingCount = 0;
    for (const ShellAssetKindRow& row : ShellAssetKindRows()) {
        auto lease = types.AcquireByToolName(
            Span<const char>(row.toolName.Data(), row.toolName.ByteCount()));
        if (!lease && lease.Error() == ErrorCode::NotFound) {
            ++missingCount;
            if (auto appended = missing.TryAppend(missing.IsEmpty() ? StringView() : ", ");
                appended) {
                (void)missing.TryAppend(row.toolName);
            }

            continue;
        }

        // 조회 오류(없음 말고)와 등록 실패는 그 형식만 빠지고 Error다(33장 33.4절 2 — 나머지 종류는
        // 남는다).
        if (!lease) {
            Log::Error(LogEditorFramework,
                       "The asset kind '{Type}' is not registered because the type could not be "
                       "found ({Error})",
                       row.toolName, ErrorCodeName(lease.Error()));
            continue;
        }

        AssetCreator create;
        if (row.create && editing != nullptr) {
            create = AssetCreator::CreateLambda(
                [&allocator = allocator_, editing](const AssetCreateArgs& args) noexcept {
                    return CreateKindAsset(allocator, *editing, args, {});
                });
        }

        auto token =
            kinds.Register({.type = lease.Value().Schema().id,
                            .displayName = Text(row.displayName),
                            .icon = row.icon,
                            .tint = row.tint,
                            .categories = AssetCategoryBit(row.category),
                            .open = {},
                            .create = Move(create),
                            .createSection = row.section != nullptr ? Text(*row.section) : Text(),
                            .lease = {}});
        if (!token) {
            Log::Error(LogEditorFramework,
                       "The asset kind '{Type}' could not be registered ({Error})", row.toolName,
                       ErrorCodeName(token.Error()));
            continue;
        }

        // 칸은 위에서 테이블 크기만큼 잡았다.
        (void)tokens_.TryPushBack(Move(token.Value()));
        if (row.classPick != nullptr && editing != nullptr) {
            RegisterClassPick(kinds, *editing, row, lease.Value());
        }
    }

    if (missingCount != 0) {
        Log::Info(LogEditorFramework,
                  "{Count} engine asset kinds are not registered because their type modules are "
                  "not in the shell type session: {Types}",
                  missingCount, missing.View());
    }

    registered_ = true;
    return Result<void>::Success();
}

void ShellAssetKinds::RegisterClassPick(AssetKindRegistry& kinds, ShellAssetEditing& editing,
                                        const ShellAssetKindRow& row,
                                        const TypeLease& type) noexcept {
    TypeId base{};
    for (const FieldSchema& field : type.Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == row.classPick->field &&
            field.value.kind == ValueKind::ClassReference) {
            base = field.value.type;
        }
    }

    if (base == TypeId{}) {
        Log::Error(LogEditorFramework, "The type '{Type}' has no class field '{Field}' to pick",
                   row.toolName, row.classPick->field);
        return;
    }

    const TypeId made = type.Id();
    const WeakPtr<AssetBrowsingToken> pending(pending_);
    auto begin = AssetCreationStarter::TryCreateLambda(
        allocator_, [&allocator = allocator_, &editing, &row, made, base,
                     pending](const AssetCreationStart& start) noexcept {
            auto request = SharedPtr<ClassPickRequest>::TryMake(allocator, allocator, editing,
                                                                start.browsing, row, made, pending);
            const Result<void> ready = request ? request.Value()->folder.TryAssign(start.folder)
                                               : Result<void>::Failure(request.Error());
            if (!ready) {
                Log::Error(LogEditorFramework, "{Name} could not be started ({Error})",
                           row.toolName, ErrorCodeName(ready.Error()));
                NotifyKindCreateFailed(allocator, editing, Text(row.displayName), ready.Error());
                return;
            }

            BeginClassPick(request.Value(), start.owner, base);
        });
    if (!begin) {
        Log::Error(LogEditorFramework, "The creation of '{Type}' could not be registered ({Error})",
                   row.toolName, ErrorCodeName(begin.Error()));
        return;
    }

    auto creation = kinds.RegisterCreation(
        {.type = made,
         .displayName = Text(row.displayName),
         .defaultName = row.classPick->defaultName,
         .icon = row.icon,
         .categories = AssetCategoryBit(row.category),
         .begin = Move(begin.Value()),
         .createSection = row.section != nullptr ? Text(*row.section) : Text(),
         .lease = {}});
    Result<void> kept = creation ? creations_.TryPushBack(Move(creation.Value()))
                                 : Result<void>::Failure(creation.Error());
    if (!kept) {
        Log::Error(LogEditorFramework, "The creation of '{Type}' could not be registered ({Error})",
                   row.toolName, ErrorCodeName(kept.Error()));
    }
}

void ShellAssetKinds::Reset() noexcept {
    pending_.Reset();
    creations_.Clear();
    tokens_.Clear();
    registered_ = false;
}

} // namespace rocks::editor
