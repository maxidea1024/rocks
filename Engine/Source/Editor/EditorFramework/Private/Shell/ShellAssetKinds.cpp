#include "ShellAssetKinds.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

namespace {

constexpr ui::VectorImageKey KindIcon(const char* name) noexcept {
    return ui::VectorImageKey::FromPath(name);
}

// 도구 이름 → 종류다(표시 이름은 UE 클래스 표시 이름을 따르고 Rocks 고유 형식은 Rocks 이름 — 색은
// 견본 Content Browser 형식 색과 같다). 같은 아이콘을 쓰는 형식이 여럿일 수 있다. Material은
// EditorMaterial 모듈이, StaticMesh·SkeletalMesh는 EditorMesh 모듈이 같은 표시 이름·아이콘·색·
// 분류로 등록한다(Docs/Design/MaterialEditor 5.8절·MeshEditor 6.4절 — 표에 두면 그 등록이
// AlreadyExists다, STD148).
constexpr ShellAssetKindRow ShellAssetKindTable[] = {
    {"MaterialInstance", Loc("AssetKind.MaterialInstance", "Material Instance"),
     KindIcon("AssetBrowser/MaterialInstance"), ui::ThemeSlot::AccentGreen,
     AssetCategory::Material},
    {"MaterialFunction", Loc("AssetKind.MaterialFunction", "Material Function"),
     KindIcon("AssetBrowser/Material"), ui::ThemeSlot::AccentGreen, AssetCategory::Material},
    {"MaterialFunctionInstance",
     Loc("AssetKind.MaterialFunctionInstance", "Material Function Instance"),
     KindIcon("AssetBrowser/Material"), ui::ThemeSlot::AccentGreen, AssetCategory::Material},
    {"MaterialAggregate", Loc("AssetKind.MaterialAggregate", "Material Aggregate"),
     KindIcon("AssetBrowser/Material"), ui::ThemeSlot::AccentGreen, AssetCategory::Material},
    {"ParameterCollection", Loc("AssetKind.ParameterCollection", "Material Parameter Collection"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material},
    {"SubsurfaceProfile", Loc("AssetKind.SubsurfaceProfile", "Subsurface Profile"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material},
    {"ToonProfile", Loc("AssetKind.ToonProfile", "Toon Profile"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen, AssetCategory::Material},
    {"Texture2D", Loc("AssetKind.Texture2D", "Texture"), KindIcon("AssetBrowser/Texture"),
     ui::ThemeSlot::AccentRed, AssetCategory::Texture},
    {"Texture2DArray", Loc("AssetKind.Texture2DArray", "Texture 2D Array"),
     KindIcon("AssetBrowser/Texture"), ui::ThemeSlot::AccentRed, AssetCategory::Texture},
    {"VolumeTexture", Loc("AssetKind.VolumeTexture", "Volume Texture"),
     KindIcon("AssetBrowser/Texture"), ui::ThemeSlot::AccentRed, AssetCategory::Texture},
    {"TextureCube", Loc("AssetKind.TextureCube", "Texture Cube"),
     KindIcon("AssetBrowser/TextureCube"), ui::ThemeSlot::AccentRed, AssetCategory::Texture},
    {"TextureCubeArray", Loc("AssetKind.TextureCubeArray", "Texture Cube Array"),
     KindIcon("AssetBrowser/TextureCube"), ui::ThemeSlot::AccentRed, AssetCategory::Texture},
    {"Skeleton", Loc("AssetKind.Skeleton", "Skeleton"), KindIcon("AssetBrowser/Skeleton"),
     ui::ThemeSlot::AccentPink, AssetCategory::Animation},
    {"AnimationClip", Loc("AssetKind.AnimationClip", "Animation Clip"),
     KindIcon("AssetBrowser/AnimationClip"), ui::ThemeSlot::AccentPink, AssetCategory::Animation},
    {"PrefabAsset", Loc("AssetKind.PrefabAsset", "Prefab"), KindIcon("AssetBrowser/Prefab"),
     ui::ThemeSlot::AccentBlue, AssetCategory::Basic},
    {"SoundClip", Loc("AssetKind.SoundClip", "Sound Clip"), KindIcon("AssetBrowser/Sound"),
     ui::ThemeSlot::AccentPurple, AssetCategory::Audio},
    {"SoundGraph", Loc("AssetKind.SoundGraph", "Sound Graph"), KindIcon("AssetBrowser/SoundEvent"),
     ui::ThemeSlot::AccentPurple, AssetCategory::Audio},
    {"SoundGraphPatch", Loc("AssetKind.SoundGraphPatch", "Sound Graph Patch"),
     KindIcon("AssetBrowser/SoundEvent"), ui::ThemeSlot::AccentPurple, AssetCategory::Audio},
    {"AttenuationSettings", Loc("AssetKind.AttenuationSettings", "Sound Attenuation"),
     KindIcon("AssetBrowser/AttenuationSettings"), ui::ThemeSlot::AccentPurple,
     AssetCategory::Audio},
    {"DialogueLine", Loc("AssetKind.DialogueLine", "Dialogue Line"), KindIcon("AssetBrowser/Sound"),
     ui::ThemeSlot::AccentPurple, AssetCategory::Audio},
    {"DialogueVoice", Loc("AssetKind.DialogueVoice", "Dialogue Voice"),
     KindIcon("AssetBrowser/Sound"), ui::ThemeSlot::AccentPurple, AssetCategory::Audio},
    {"FloatCurveAsset", Loc("AssetKind.FloatCurveAsset", "Float Curve"),
     KindIcon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow, AssetCategory::Misc},
    {"VectorCurveAsset", Loc("AssetKind.VectorCurveAsset", "Vector Curve"),
     KindIcon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow, AssetCategory::Misc},
    {"ColorCurveAsset", Loc("AssetKind.ColorCurveAsset", "Color Curve"),
     KindIcon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow, AssetCategory::Misc},
    {"CurveTableAsset", Loc("AssetKind.CurveTableAsset", "Curve Table"),
     KindIcon("AssetBrowser/DataTable"), ui::ThemeSlot::AccentYellow, AssetCategory::Misc},
    {"InputAction", Loc("AssetKind.InputAction", "Input Action"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentYellow, AssetCategory::Input},
    {"InputContext", Loc("AssetKind.InputContext", "Input Context"),
     KindIcon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentYellow, AssetCategory::Input},
    {"PhysicalMaterial", Loc("AssetKind.PhysicalMaterial", "Physical Material"),
     KindIcon("AssetBrowser/PhysicsAsset"), ui::ThemeSlot::AccentBlue, AssetCategory::Physics},
    {"WidgetAsset", Loc("AssetKind.WidgetAsset", "Widget"), KindIcon("AssetBrowser/WidgetAsset"),
     ui::ThemeSlot::AccentBlue, AssetCategory::UI},
    // 지형 칠하기 층 정보다(UE ULandscapeLayerInfoObject "Landscape Layer Info" — 편집기 없이 일반
    // 에셋 창으로 연다).
    {"TerrainLayerInfo", Loc("AssetKind.TerrainLayerInfo", "Terrain Layer Info"),
     KindIcon("AssetBrowser/Landscape"), ui::ThemeSlot::AccentBlue, AssetCategory::Misc},
};

} // namespace

Span<const ShellAssetKindRow> ShellAssetKindRows() noexcept {
    return Span<const ShellAssetKindRow>(ShellAssetKindTable);
}

ShellAssetKinds::ShellAssetKinds(Allocator& allocator) noexcept
    : allocator_(allocator), tokens_(allocator) {
}

Result<void> ShellAssetKinds::Register(AssetKindRegistry& kinds, TypeRegistry& types) noexcept {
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

        auto token = kinds.Register({.type = lease.Value().Schema().id,
                                     .displayName = Text(row.displayName),
                                     .icon = row.icon,
                                     .tint = row.tint,
                                     .categories = AssetCategoryBit(row.category),
                                     .open = {},
                                     .lease = {}});
        if (!token) {
            Log::Error(LogEditorFramework,
                       "The asset kind '{Type}' could not be registered ({Error})", row.toolName,
                       ErrorCodeName(token.Error()));
            continue;
        }

        // 칸은 위에서 표 크기만큼 잡았다.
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
