#include "ShellAssetKinds.h"

#include "ShellAssetEditing.h"

#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr ui::VectorImageKey KindIcon(const char* name) noexcept {
    return ui::VectorImageKey::FromPath(name);
}

// 도구 이름 → 종류다(표시 이름은 UE 클래스 표시 이름을 따르고 Rocks 고유 형식은 Rocks 이름 — 색은
// 견본 Content Browser 형식 색과 같다). 같은 아이콘을 쓰는 형식이 여럿일 수 있다. Material·
// MaterialFunction·MaterialInstance·MaterialFunctionInstance는 EditorMaterial 모듈이,
// StaticMesh·SkeletalMesh는 EditorMesh 모듈이, 텍스처 다섯은 EditorTexture 모듈이,
// Font·FontFace는 EditorFont 모듈이, 입력 액션·컨텍스트·진동은 EditorInputActions 모듈이
// 등록한다(Docs/Design/MaterialEditor 5.8절·MeshEditor 6.4절·TextureEditor 7.3절 — 테이블에 두면 그
// 등록이 AlreadyExists다, STD148).
constexpr ShellAssetKindRow ShellAssetKindTable[] = {
    {"MaterialAggregate", Loc("AssetKind.MaterialAggregate", "Material Aggregate"),
     KindIcon("AssetBrowser/Material"), ui::ThemeSlot::AccentGreen, AssetCategory::Material, true},
    {"ParameterCollection", Loc("AssetKind.ParameterCollection", "Material Parameter Collection"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material, true},
    {"SubsurfaceProfile", Loc("AssetKind.SubsurfaceProfile", "Subsurface Profile"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material, true},
    {"SpecularProfile", Loc("AssetKind.SpecularProfile", "Specular Profile"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material, true},
    {"ToonProfile", Loc("AssetKind.ToonProfile", "Toon Profile"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material, true},
    // 값만 있는 에셋이라 텍스처 편집기 대신 일반 에셋 창으로 연다.
    {"RuntimeVirtualTexture", Loc("AssetKind.RuntimeVirtualTexture", "Runtime Virtual Texture"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentRed, AssetCategory::Texture, true},
    {"Skeleton", Loc("AssetKind.Skeleton", "Skeleton"), KindIcon("AssetBrowser/Skeleton"),
     ui::ThemeSlot::AccentPink, AssetCategory::Animation},
    {"AnimationClip", Loc("AssetKind.AnimationClip", "Animation Clip"),
     KindIcon("AssetBrowser/AnimationClip"), ui::ThemeSlot::AccentPink, AssetCategory::Animation},
    {"PrefabAsset", Loc("AssetKind.PrefabAsset", "Prefab"), KindIcon("AssetBrowser/Prefab"),
     ui::ThemeSlot::AccentBlue, AssetCategory::Basic},
    {"FloatCurveAsset", Loc("AssetKind.FloatCurveAsset", "Float Curve"),
     KindIcon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow, AssetCategory::Data},
    {"VectorCurveAsset", Loc("AssetKind.VectorCurveAsset", "Vector Curve"),
     KindIcon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow, AssetCategory::Data},
    {"ColorCurveAsset", Loc("AssetKind.ColorCurveAsset", "Color Curve"),
     KindIcon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow, AssetCategory::Data},
    {"CurveTableAsset", Loc("AssetKind.CurveTableAsset", "Curve Table"),
     KindIcon("AssetBrowser/DataTable"), ui::ThemeSlot::AccentYellow, AssetCategory::Data},
    // 화면 터치 조작이다(UE "Touch Interface Setup" — 편집기 없이 일반 에셋 창으로 연다).
    {"TouchControlsAsset", Loc("AssetKind.TouchControlsAsset", "Touch Controls"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentYellow, AssetCategory::Input, true},
    {"PhysicalMaterial", Loc("AssetKind.PhysicalMaterial", "Physical Material"),
     KindIcon("AssetBrowser/PhysicsAsset"), ui::ThemeSlot::AccentBlue, AssetCategory::Physics,
     true},
    // 색마다 다른 물리 재질을 주는 그림이다(UE UPhysicalMaterialMask — 빈 채로 만들고 에셋 메뉴의
    // "Import..."로 그림을 넣는다, Docs/Design/PhysicsModule 14.12절).
    {"PhysicalMaterialMask", Loc("AssetKind.PhysicalMaterialMask", "Physical Material Mask"),
     KindIcon("AssetBrowser/PhysicsAsset"), ui::ThemeSlot::AccentBlue, AssetCategory::Physics,
     true},
    // 스킨 메시의 몸과 관절이다(UE UPhysicsAsset). 전용 편집기가 생기기 전까지 일반 에셋 창으로
    // 연다.
    {"PhysicsAsset", Loc("AssetKind.PhysicsAsset", "Physics Asset"),
     KindIcon("AssetBrowser/PhysicsAsset"), ui::ThemeSlot::AccentOrange, AssetCategory::Physics},
    {"WidgetAsset", Loc("AssetKind.WidgetAsset", "Widget"), KindIcon("AssetBrowser/WidgetAsset"),
     ui::ThemeSlot::AccentBlue, AssetCategory::UI},
    // 지형 칠하기 층 정보다(UE ULandscapeLayerInfoObject "Landscape Layer Info" — 편집기 없이 일반
    // 에셋 창으로 연다).
    {"TerrainLayerInfo", Loc("AssetKind.TerrainLayerInfo", "Terrain Layer Info"),
     KindIcon("AssetBrowser/Landscape"), ui::ThemeSlot::AccentBlue, AssetCategory::Misc},
    {"TerrainGrassType", Loc("AssetKind.TerrainGrassType", "Terrain Grass Type"),
     KindIcon("AssetBrowser/Landscape"), ui::ThemeSlot::AccentBlue, AssetCategory::Foliage, true},
    // 레벨의 층이다(UE Data Layer·HLOD Layer).
    {"WorldLayerAsset", Loc("AssetKind.WorldLayerAsset", "World Layer"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentBlue, AssetCategory::World, true},
    {"HlodLayerAsset", Loc("AssetKind.HlodLayerAsset", "HLOD Layer"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentBlue, AssetCategory::World, true},
    {"InputIconSet", Loc("AssetKind.InputIconSet", "Input Icon Set"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentYellow, AssetCategory::Input, true},
    {"RichTextStyleSheet", Loc("AssetKind.RichTextStyleSheet", "Rich Text Style Sheet"),
     KindIcon("AssetBrowser/DataTable"), ui::ThemeSlot::AccentBlue, AssetCategory::UI, true},
    {"AbilityInputMap", Loc("AssetKind.AbilityInputMap", "Ability Input Map"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Gameplay, true},
    {"AbilityKit", Loc("AssetKind.AbilityKit", "Ability Kit"), KindIcon("AssetBrowser/DataAsset"),
     ui::ThemeSlot::AccentGreen, AssetCategory::Gameplay, true},
};

constexpr TextLiteral KindCreateFailedText =
    Loc("AssetKind.CreateFailed", "{Name} could not be created");

// 기본값 객체로 새 에셋을 만든다(33.12절 13).
Result<AssetId> CreateDefaultAsset(Allocator& allocator, ShellAssetEditing& editing,
                                   const AssetCreateArgs& args) noexcept {
    AssetOperationReport report(allocator);
    const Result<void> created = editing.Assets().CreateAsset(args.path, args.type, {}, report);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogEditorFramework, "'{Path}' could not be created ({Error}, {Diagnostic})",
               args.path, ErrorCodeName(created.Error()),
               AssetDiagnosticName(report.diagnostic.code));
    if (EditorNotifications* notifications = editing.Notifications(); notifications != nullptr) {
        ui::NotificationInfo info(allocator);
        info.text = Text::Format(KindCreateFailedText, {{"Name", Text::FromValue(args.path)}});
        info.subText = Text::FromValue(ErrorCodeName(created.Error()));
        info.defaultState = ui::NotificationCompletionState::Fail;
        (void)notifications->AddShowLogLink(info);
        (void)notifications->Add(Move(info));
    }

    return Result<AssetId>::Failure(created.Error());
}

} // namespace

Span<const ShellAssetKindRow> ShellAssetKindRows() noexcept {
    return Span<const ShellAssetKindRow>(ShellAssetKindTable);
}

ShellAssetKinds::ShellAssetKinds(Allocator& allocator) noexcept
    : allocator_(allocator), tokens_(allocator) {
}

Result<void> ShellAssetKinds::Register(AssetKindRegistry& kinds, TypeRegistry& types,
                                       ShellAssetEditing* editing) noexcept {
    if (registered_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto reserved = tokens_.TryReserve(ShellAssetKindRows().Size()); !reserved) {
        return reserved;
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
                    return CreateDefaultAsset(allocator, *editing, args);
                });
        }

        auto token = kinds.Register({.type = lease.Value().Schema().id,
                                     .displayName = Text(row.displayName),
                                     .icon = row.icon,
                                     .tint = row.tint,
                                     .categories = AssetCategoryBit(row.category),
                                     .open = {},
                                     .create = Move(create),
                                     .lease = {}});
        if (!token) {
            Log::Error(LogEditorFramework,
                       "The asset kind '{Type}' could not be registered ({Error})", row.toolName,
                       ErrorCodeName(token.Error()));
            continue;
        }

        // 칸은 위에서 테이블 크기만큼 잡았다.
        (void)tokens_.TryPushBack(Move(token.Value()));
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

void ShellAssetKinds::Reset() noexcept {
    tokens_.Clear();
    registered_ = false;
}

} // namespace rocks::editor
