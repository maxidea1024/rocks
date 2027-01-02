#include <Core/Diagnostics/Log.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Style/ClassIcons.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

namespace {

// 이름과 그림 경로다(Engine/Content/Editor/Icons 아래).
struct ClassIconEntry {
    StringView name;
    StringView path;
};

constexpr ClassIconEntry ClassIconTable[] = {
    // 첫 항목이 기본 아이콘이다(Fallback).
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
    {"AmbientSound", "ClassIcons/AudioComponent"},
    {"AudioVolume", "ClassIcons/AudioVolume"},
    {"LevelScript", "ClassIcons/LevelScript"},
    {"StaticMeshActor", "ClassIcons/StaticMeshActor"},
    {"SkeletalMeshActor", "ClassIcons/SkeletalMeshActor"},
    {"TextRenderActor", "ClassIcons/TextRenderActor"},
    // 컴포넌트다(47.4.1절 2). 같은 일을 하는 Actor가 있으면 그 그림을 같이 쓴다.
    {"Component", "ClassIcons/Component"},
    {"SceneComponent", "ClassIcons/SceneComponent"},
    {"CameraComponent", "ClassIcons/CameraComponent"},
    {"AudioComponent", "ClassIcons/AudioComponent"},
    {"ReverbZoneComponent", "ClassIcons/AudioVolume"},
    {"HapticComponent", "ClassIcons/HapticComponent"},
    {"PointLightComponent", "ClassIcons/PointLight"},
    {"SpotLightComponent", "ClassIcons/SpotLight"},
    {"DirectionalLightComponent", "ClassIcons/DirectionalLight"},
    {"RectLightComponent", "ClassIcons/RectLight"},
    {"SkyLightComponent", "ClassIcons/SkyLight"},
    {"BoxComponent", "ClassIcons/TriggerBox"},
    {"SphereComponent", "ClassIcons/TriggerSphere"},
    {"CapsuleComponent", "ClassIcons/TriggerCapsule"},
    {"SkyAtmosphereComponent", "ClassIcons/SkyAtmosphere"},
    {"HeightFogComponent", "ClassIcons/HeightFog"},
    {"DecalComponent", "ClassIcons/DecalActor"},
    {"SphereReflectionCaptureComponent", "ClassIcons/SphereReflectionCapture"},
    {"BoxReflectionCaptureComponent", "ClassIcons/BoxReflectionCapture"},
    {"PlaneReflectionCaptureComponent", "ClassIcons/PlaneReflectionCapture"},
    {"StaticMeshComponent", "ClassIcons/StaticMeshActor"},
    {"SkinnedMeshComponent", "ClassIcons/SkeletalMeshActor"},
    {"TextRenderComponent", "ClassIcons/TextRenderActor"},
    // 지형의 edit layer다. 종류를 고르는 창과 지형 패널의 목록이 보인다.
    {"TerrainStandardLayer", "ClassIcons/TerrainStandardLayer"},
    {"TerrainPatchLayer", "ClassIcons/TerrainPatchLayer"},
    {"TerrainSplineLayer", "ClassIcons/TerrainSplineLayer"},
    // 기본 도형 그림이다(타입 이름이 아니다 — 배치 목록이 이름으로 찾는다, UE ClassIcon.Cube
    // 등).
    {"Cube", "ClassIcons/Cube"},
    {"Sphere", "ClassIcons/Sphere"},
    {"Cylinder", "ClassIcons/Cylinder"},
    {"Cone", "ClassIcons/Cone"},
    {"Plane", "ClassIcons/Plane"}};

// 사슬을 오르는 최대 깊이다(등록부가 순환을 막지만 끝없는 루프를 막는 안전 장치 — 넘으면 Actor
// 아이콘).
constexpr uint32 ClassIconMaxDepth = 64;

const ClassIconEntry* FindClassIconEntry(StringView name) noexcept {
    for (const ClassIconEntry& entry : ClassIconTable) {
        if (entry.name == name) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace

Result<StringView> ClassIcons::NameOf(TypeRegistry& types, TypeId type) noexcept {
    TypeId current = type;
    for (uint32 depth = 0; depth < ClassIconMaxDepth && current != TypeId{}; ++depth) {
        auto lease = types.Acquire(current);
        if (!lease) {
            return Result<StringView>::Failure(lease.Error());
        }

        const TypeSchema& schema = lease.Value().Schema();
        const StringView toolName(schema.toolName.Data(), schema.toolName.Size());
        if (const ClassIconEntry* entry = FindClassIconEntry(toolName)) {
            return Result<StringView>::Success(entry->name);
        }

        current = schema.baseType;
    }

    if (current != TypeId{}) {
        Log::Warning(LogEditorFramework,
                     "The class icon chain is deeper than {Depth} types; the Actor icon is used",
                     ClassIconMaxDepth);
    }

    return Result<StringView>::Success(ClassIconTable[0].name);
}

ui::VectorImageKey ClassIcons::KeyOf(StringView name) noexcept {
    const ClassIconEntry* entry = FindClassIconEntry(name);
    if (entry == nullptr) {
        Log::Error(LogEditorFramework, "'{Name}' is not a class icon name; the Actor icon is used",
                   name);
        return Fallback();
    }

    return ui::VectorImageKey::FromPath(entry->path);
}

ui::VectorImageKey ClassIcons::Fallback() noexcept {
    return ui::VectorImageKey::FromPath(ClassIconTable[0].path);
}

} // namespace rocks::editor
