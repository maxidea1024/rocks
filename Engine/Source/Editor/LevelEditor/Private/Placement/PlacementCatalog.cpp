#include "PlacementCatalog.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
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

// 기본 도형 표다(36.3절 24 STD230 — UE PlacementModeModule.cpp 194–247행 순서·글, 놓는 타입은
// StaticMeshActor, 그림은 클래스 아이콘 표의 도형 이름).
struct PlacementShape {
    StringView path;
    StringView iconName;
    TextLiteral label;
};

constexpr StringView PlacementShapeActorType = "StaticMeshActor";

constexpr PlacementShape PlacementShapes[] = {
    {"/Engine/BasicShapes/Cube", "Cube", Loc("LevelEditor.Placement.Shape.Cube", "Cube")},
    {"/Engine/BasicShapes/Sphere", "Sphere", Loc("LevelEditor.Placement.Shape.Sphere", "Sphere")},
    {"/Engine/BasicShapes/Cylinder", "Cylinder",
     Loc("LevelEditor.Placement.Shape.Cylinder", "Cylinder")},
    {"/Engine/BasicShapes/Cone", "Cone", Loc("LevelEditor.Placement.Shape.Cone", "Cone")},
    {"/Engine/BasicShapes/Plane", "Plane", Loc("LevelEditor.Placement.Shape.Plane", "Plane")}};

// 클래스 아이콘 표다(이름과 그림 경로 — Engine/Content/Editor/Icons/ClassIcons, 36.3절 4).
struct PlacementClassIcon {
    StringView name;
    StringView path;
};

constexpr PlacementClassIcon PlacementClassIcons[] = {
    {"Actor", "ClassIcons/Actor"},
    {"Character", "ClassIcons/Character"},
    {"Pawn", "ClassIcons/Pawn"},
    {"PointLight", "ClassIcons/PointLight"},
    {"SpotLight", "ClassIcons/SpotLight"},
    {"DirectionalLight", "ClassIcons/DirectionalLight"},
    {"RectLight", "ClassIcons/RectLight"},
    {"SkyLight", "ClassIcons/SkyLight"},
    {"PlayerStart", "ClassIcons/PlayerStart"},
    {"TriggerBox", "ClassIcons/TriggerBox"},
    {"TriggerSphere", "ClassIcons/TriggerSphere"},
    {"TriggerCapsule", "ClassIcons/TriggerCapsule"},
    {"SkyAtmosphere", "ClassIcons/SkyAtmosphere"},
    {"HeightFog", "ClassIcons/HeightFog"},
    {"DecalActor", "ClassIcons/DecalActor"},
    {"SphereReflectionCapture", "ClassIcons/SphereReflectionCapture"},
    {"BoxReflectionCapture", "ClassIcons/BoxReflectionCapture"},
    {"PlaneReflectionCapture", "ClassIcons/PlaneReflectionCapture"},
    {"Volume", "ClassIcons/Volume"},
    {"StaticMeshActor", "ClassIcons/StaticMeshActor"},
    {"SkeletalMeshActor", "ClassIcons/SkeletalMeshActor"},
    // 기본 도형 그림이다(타입 이름이 아니다 — PlacementShapes가 이름으로 찾는다, UE ClassIcon.Cube
    // 등).
    {"Cube", "ClassIcons/Cube"},
    {"Sphere", "ClassIcons/Sphere"},
    {"Cylinder", "ClassIcons/Cylinder"},
    {"Cone", "ClassIcons/Cone"},
    {"Plane", "ClassIcons/Plane"}};

// 사슬을 오르는 최대 깊이다(등록부가 순환을 막지만 끝없는 루프를 막는 안전 장치 — 넘으면 Actor
// 아이콘).
constexpr uint32 PlacementMaxIconDepth = 64;

const PlacementClassIcon* FindPlacementClassIcon(StringView name) noexcept {
    for (const PlacementClassIcon& icon : PlacementClassIcons) {
        if (icon.name == name) {
            return &icon;
        }
    }

    return nullptr;
}

const PlacementShape* FindPlacementShape(StringView path) noexcept {
    for (const PlacementShape& shape : PlacementShapes) {
        if (shape.path == path) {
            return &shape;
        }
    }

    return nullptr;
}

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

// 항목 순서다(표시 이름 원문 byte 순, 같으면 TypeId 순 — 결정적, 언어마다 순서가 바뀌지 않는다).
bool PlacementItemBefore(const PlacementItem& left, const PlacementItem& right) noexcept {
    const int order = StringView::CompareBytes(left.displayName.SourcePattern(),
                                               right.displayName.SourcePattern());
    if (order != 0) {
        return order < 0;
    }

    return left.type.high != right.type.high ? left.type.high < right.type.high
                                             : left.type.low < right.type.low;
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
            // `/`로 시작하면 에셋 경로다(타입 도구 이름과 겹치지 않는다 — 36.3절 24).
            auto added = name.StartsWith("/") ? AppendShape(name, out) : AppendNamed(name, out);
            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    case PlacementCategory::Shapes:
        for (const PlacementShape& shape : PlacementShapes) {
            if (auto added = AppendShape(shape.path, out); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    case PlacementCategory::Volumes:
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

Result<StringView> PlacementCatalog::ClassIconName(TypeId type) noexcept {
    TypeId current = type;
    for (uint32 depth = 0; depth < PlacementMaxIconDepth && current != TypeId{}; ++depth) {
        auto lease = types_.Acquire(current);
        if (!lease) {
            return Result<StringView>::Failure(lease.Error());
        }

        const TypeSchema& schema = lease.Value().Schema();
        if (const PlacementClassIcon* icon = FindPlacementClassIcon(PlacementToolName(schema))) {
            return Result<StringView>::Success(icon->name);
        }

        current = schema.baseType;
    }

    if (current != TypeId{}) {
        Log::Warning(LogLevelEditor,
                     "The class icon chain is deeper than {Depth} types; the Actor icon is used",
                     PlacementMaxIconDepth);
    }

    return Result<StringView>::Success(PlacementClassIcons[0].name);
}

ui::VectorImageKey PlacementCatalog::ClassIconKey(StringView iconName) noexcept {
    const PlacementClassIcon* icon = FindPlacementClassIcon(iconName);
    if (icon == nullptr) {
        Log::Error(LogLevelEditor, "'{Name}' is not a class icon name; the Actor icon is used",
                   iconName);
        icon = &PlacementClassIcons[0];
    }

    return ui::VectorImageKey::FromPath(icon->path);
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
    const PlacementShape* shape = FindPlacementShape(path);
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
    item.iconName = shape->iconName;
    item.icon = ClassIconKey(shape->iconName);
    item.asset = shape->path;
    return out.TryPushBack(Move(item));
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

    out.Sort(&PlacementItemBefore);
    return Result<void>::Success();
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

    auto icon = ClassIconName(schema.id);
    if (!icon) {
        return Result<void>::Failure(icon.Error());
    }

    item.iconName = icon.Value();
    item.icon = ClassIconKey(icon.Value());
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
