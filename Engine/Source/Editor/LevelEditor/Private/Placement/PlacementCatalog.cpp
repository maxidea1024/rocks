#include "PlacementCatalog.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Style/BasicShapes.h>
#include <EditorFramework/Style/ClassIcons.h>
#include <Localization/TextSort.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Volume.generated.h>

// 배치 목록이다(Docs/Design/RocksStrata STD184·36.3절 14).
namespace rocks::editor {

namespace {

// 분류 표다(UE PlacementModeModule.cpp 163–272행의 항목 순서 — Rocks 타입 도구 이름).
constexpr StringView PlacementBasicTypes[] = {
    "Actor", "Character", "Pawn", "PointLight", "PlayerStart", "TriggerBox", "TriggerSphere"};
constexpr StringView PlacementLightTypes[] = {"DirectionalLight", "PointLight", "SpotLight",
                                              "RectLight", "SkyLight"};
// UE AExponentialHeightFog는 Rocks HeightFog다. 없는 타입은 빠지고 Info다(생기면 나온다).
constexpr StringView PlacementVisualEffectTypes[] = {
    "PostProcessVolume", "SkyAtmosphere",           "VolumetricCloud",      "HeightFog",
    "LocalFogVolume",    "SphereReflectionCapture", "BoxReflectionCapture", "PlanarReflection",
    "DecalActor"};

// `Volume`의 파생이 아니지만 Volumes에 보이는 타입이다(UE는 자기 모듈이 OnPlacementModeRefresh에서
// 더한다).
constexpr StringView PlacementOtherVolumeTypes[] = {"VirtualTextureVolume"};

// 기본 도형을 놓는 타입이다(36.3절 24 STD230 — 도형 표는 EditorFramework BasicShapes).
constexpr StringView PlacementShapeActorType = "StaticMeshActor";

StringView PlacementToolName(const TypeSchema& schema) noexcept {
    return StringView(schema.toolName.Data(), schema.toolName.Size());
}

// 고를 수 있는 배치 타입인지다(36.3절 14 — Actor 파생 클래스, Abstract·Deprecated·NotPlaceable
// 아님, allowHidden이 거짓이면 HiddenInPicker도 아님).
bool IsPlaceableActorType(const TypeLease& lease, bool allowHidden) noexcept {
    if (lease.Kind() != TypeKind::Class || !lease.IsA(ObjectTypeIdOf<Actor>())) {
        return false;
    }

    const TypeSchema& schema = lease.Schema();
    if (HasFlag(schema.flags, TypeFlags::Abstract) ||
        HasFlag(schema.flags, TypeFlags::Deprecated)) {
        return false;
    }

    if (schema.editor == nullptr) {
        return true;
    }

    if (HasFlag(schema.editor->flags, TypeEditFlags::NotPlaceable)) {
        return false;
    }

    return allowHidden || !HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker);
}

// 항목 순서다: 보이는 이름(화면 언어 순 — UE도 CompareTo다) → TypeId.
Result<void> AppendPlacementItemKey(const PlacementItem& item, ShownTextKey& key) noexcept {
    auto added = key.Append(item.displayName);
    if (added) {
        added = key.AppendNumber(item.type.high);
    }

    return added ? key.AppendNumber(item.type.low) : Move(added);
}

} // namespace

PlacementCatalog::PlacementCatalog(Allocator& allocator, TypeRegistry& types) noexcept
    : allocator_(allocator), types_(types), ownLeftOut_(allocator), leftOut_(ownLeftOut_) {
}

PlacementCatalog::PlacementCatalog(Allocator& allocator, TypeRegistry& types,
                                   Array<String>& leftOut) noexcept
    : allocator_(allocator), types_(types), ownLeftOut_(allocator), leftOut_(leftOut) {
}

Span<const StringView> PlacementCatalog::CategoryTable(PlacementCategory category) noexcept {
    switch (category) {
    case PlacementCategory::Basic:
        return Span<const StringView>(PlacementBasicTypes);
    case PlacementCategory::Lights:
        return Span<const StringView>(PlacementLightTypes);
    case PlacementCategory::VisualEffects:
        return Span<const StringView>(PlacementVisualEffectTypes);
    default:
        return {};
    }
}

Result<void> PlacementCatalog::Collect(PlacementCategory category, Span<const StringView> recent,
                                       Array<PlacementItem>& out) noexcept {
    out.Clear();
    switch (category) {
    case PlacementCategory::Recent:
        for (const StringView name : recent) {
            // `/`로 시작하면 기본 도형 경로, `asset:`으로 시작하면 에셋 id다(타입 도구 이름과
            // 겹치지 않는다 — 36.3절 24·25).
            auto added = name.StartsWith("/")         ? AppendShape(name, out)
                         : IsPlacementAssetName(name) ? AppendAsset(name, out)
                                                      : AppendNamed(name, out);
            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    case PlacementCategory::Shapes:
        for (const BasicShape& shape : BasicShapes::All()) {
            if (auto added = AppendShape(shape.path, out); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    case PlacementCategory::Volumes:
        for (const StringView name : PlacementOtherVolumeTypes) {
            if (auto added = AppendNamed(name, out); !added) {
                return added;
            }
        }

        // 위의 항목까지 함께 줄 세운다.
        return AppendDerived(ObjectTypeIdOf<Volume>(), out);
    case PlacementCategory::All:
        return AppendDerived(ObjectTypeIdOf<Actor>(), out);
    default:
        break;
    }

    for (const StringView name : CategoryTable(category)) {
        if (auto added = AppendNamed(name, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PlacementCatalog::AppendNamed(StringView name, Array<PlacementItem>& out) noexcept {
    auto lease = types_.AcquireByToolName(Span<const char>(name.Data(), name.ByteCount()));
    // 없는 이름(NotFound)·빈 이름(InvalidArgument — 사용자 파일의 Recent)은 빠짐이다.
    if (!lease && lease.Error() != ErrorCode::NotFound &&
        lease.Error() != ErrorCode::InvalidArgument) {
        return Result<void>::Failure(lease.Error());
    }

    if (!lease || !IsPlaceableActorType(lease.Value(), true)) {
        if (NoteLeftOut(name)) {
            Log::Info(LogLevelEditor,
                      "The placement entry '{Type}' is not a registered placeable actor type; it "
                      "is left out",
                      name);
        }

        return Result<void>::Success();
    }

    return Append(lease.Value(), out);
}

Result<void> PlacementCatalog::AppendShape(StringView path, Array<PlacementItem>& out) noexcept {
    const BasicShape* shape = BasicShapes::Find(path);
    if (shape == nullptr) {
        if (NoteLeftOut(path)) {
            Log::Info(LogLevelEditor,
                      "The placement entry '{Path}' is not a basic shape; it is left out", path);
        }

        return Result<void>::Success();
    }

    auto lease = types_.AcquireByToolName(
        Span<const char>(PlacementShapeActorType.Data(), PlacementShapeActorType.ByteCount()));
    if (!lease && lease.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(lease.Error());
    }

    // 놓을 타입이 없으면 도형 전체가 빠진다(Info는 타입 이름으로 한 번 — 36.3절 14).
    if (!lease || !IsPlaceableActorType(lease.Value(), true)) {
        if (NoteLeftOut(PlacementShapeActorType)) {
            Log::Info(LogLevelEditor,
                      "The placement entry '{Type}' is not a registered placeable actor type; it "
                      "is left out",
                      PlacementShapeActorType);
        }

        return Result<void>::Success();
    }

    PlacementItem item(out.GetAllocator());
    item.type = lease.Value().Schema().id;
    if (auto named = item.typeName.TryAssign(PlacementShapeActorType); !named) {
        return named;
    }

    item.displayName = Text(shape->label);
    item.iconName = shape->name;
    item.icon = ClassIcons::KeyOf(shape->name);
    item.asset = shape->path;
    return out.TryPushBack(Move(item));
}

Result<void> PlacementCatalog::AppendAsset(StringView name, Array<PlacementItem>& out) noexcept {
    const auto id = ParsePlacementAssetName(name);
    PlacementAsset asset(allocator_);
    Result<void> found = !id                      ? Result<void>::Failure(id.Error())
                         : assetFinder_.IsBound() ? assetFinder_.Execute(id.Value(), asset)
                                                  : Result<void>::Failure(ErrorCode::NotReady);
    if (!found) {
        if (found.Error() == ErrorCode::OutOfMemory) {
            return found;
        }

        // 지운 에셋은 목록에 남아 있어도 메뉴에 나오지 않는다(되돌리면 다시 나온다).
        if (NoteLeftOut(name)) {
            Log::Info(LogLevelEditor,
                      "The placement entry '{Asset}' is not an asset that can be placed ({Error}); "
                      "it is left out",
                      name, ErrorCodeName(found.Error()));
        }

        return Result<void>::Success();
    }

    auto lease = types_.Acquire(asset.actor);
    if (!lease && lease.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(lease.Error());
    }

    if (!lease || !IsPlaceableActorType(lease.Value(), true)) {
        if (NoteLeftOut(name)) {
            Log::Info(LogLevelEditor,
                      "The placement entry '{Asset}' makes an actor that cannot be placed; it is "
                      "left out",
                      name);
        }

        return Result<void>::Success();
    }

    if (auto added = Append(lease.Value(), out); !added) {
        return added;
    }

    // 글과 아이콘은 에셋의 것이다(UE Recently Placed의 에셋 항목 — 에셋 이름).
    PlacementItem& item = out[out.Size() - 1];
    item.displayName = Text::FromValue(asset.Name());
    item.help = Text{};
    item.assetId = id.Value();
    if (!asset.icon.IsNull()) {
        item.icon = asset.icon;
    }

    return Result<void>::Success();
}

Result<void> PlacementCatalog::AppendDerived(TypeId base, Array<PlacementItem>& out) noexcept {
    Array<TypeVersionEntry> listed(allocator_);
    if (auto got = types_.ListTypeVersions(listed); !got) {
        return got;
    }

    for (const TypeVersionEntry& entry : listed) {
        if (entry.kind != TypeKind::Class) {
            continue;
        }

        auto lease = types_.Acquire(entry.type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (!lease.Value().IsA(base) || !IsPlaceableActorType(lease.Value(), false)) {
            continue;
        }

        if (auto added = Append(lease.Value(), out); !added) {
            return added;
        }
    }

    return SortByShownText(out.View(), CurrentTextContext(), &AppendPlacementItemKey);
}

Result<void> PlacementCatalog::Append(const TypeLease& lease, Array<PlacementItem>& out) noexcept {
    const TypeSchema& schema = lease.Schema();
    PlacementItem item(out.GetAllocator());
    item.type = schema.id;
    if (auto named = item.typeName.TryAssign(PlacementToolName(schema)); !named) {
        return named;
    }

    auto shown = TypeDisplayName(schema);
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    item.displayName = Move(shown.Value());
    auto helped = TypeHelp(schema);
    if (!helped) {
        return Result<void>::Failure(helped.Error());
    }

    item.help = Move(helped.Value());

    auto icon = ClassIcons::NameOf(types_, schema.id);
    if (!icon) {
        return Result<void>::Failure(icon.Error());
    }

    item.iconName = icon.Value();
    item.icon = ClassIcons::KeyOf(icon.Value());
    return out.TryPushBack(Move(item));
}

bool PlacementCatalog::NoteLeftOut(StringView name) noexcept {
    for (const String& noted : leftOut_) {
        if (EqualsIgnoringAsciiCase(noted.View(), name)) {
            return false;
        }
    }

    String copy(allocator_);
    if (copy.TryAssign(name) && leftOut_.TryPushBack(Move(copy))) {
        return true;
    }

    // 기록하지 못해도 알린다(다음에 다시 알릴 수 있다).
    return true;
}

} // namespace rocks::editor
