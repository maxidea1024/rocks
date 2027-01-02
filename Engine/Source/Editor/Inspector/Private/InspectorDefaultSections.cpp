#include "InspectorDefaultSections.h"

#include "InspectorActorLayout.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

// 구획 단추 글이다(UE FDetailCustomizationsModule·FLandscapeEditorModule과 같은 글).
constexpr TextLiteral GeneralText = Loc("Inspector.Section.General", "General");
constexpr TextLiteral ActorText = Loc("Inspector.Section.Actor", "Actor");
constexpr TextLiteral MiscText = Loc("Inspector.Section.Misc", "Misc");
constexpr TextLiteral StreamingText = Loc("Inspector.Section.Streaming", "Streaming");
constexpr TextLiteral AudioText = Loc("Inspector.Section.Audio", "Audio");
constexpr TextLiteral LODText = Loc("Inspector.Section.LOD", "LOD");
constexpr TextLiteral PhysicsText = Loc("Inspector.Section.Physics", "Physics");
constexpr TextLiteral RenderingText = Loc("Inspector.Section.Rendering", "Rendering");
constexpr TextLiteral AnimationText = Loc("Inspector.Section.Animation", "Animation");
constexpr TextLiteral MovementText = Loc("Inspector.Section.Movement", "Movement");
constexpr TextLiteral ColorGradingText = Loc("Inspector.Section.ColorGrading", "Color Grading");
constexpr TextLiteral FilmText = Loc("Inspector.Section.Film", "Film");
constexpr TextLiteral GlobalIlluminationText =
    Loc("Inspector.Section.GlobalIllumination", "Global Illumination");
constexpr TextLiteral LensText = Loc("Inspector.Section.Lens", "Lens");
constexpr TextLiteral PathTracingText = Loc("Inspector.Section.PathTracing", "Path Tracing");
constexpr TextLiteral ReflectionsText = Loc("Inspector.Section.Reflections", "Reflections");
constexpr TextLiteral CameraOptionsText = Loc("Inspector.Section.CameraOptions", "Camera Options");
constexpr TextLiteral CameraText = Loc("Inspector.Section.Camera", "Camera");
constexpr TextLiteral PostProcessText = Loc("Inspector.Section.PostProcess", "Post Process");
constexpr TextLiteral CurrentCameraSettingsText =
    Loc("Inspector.Section.CurrentCameraSettings", "Current Camera Settings");

// 구획마다의 범주다(타입 이름 + 구획 이름). UE 이름과 다른 우리 범주는 같은 뜻의 것을 쓴다: World
// Partition은 Actor Streaming·World Streaming, Lightmass는 Light Bake다.
constexpr StringView ObjectGeneralCategories[] = {"Default"};
constexpr StringView ActorActorCategories[] = {"Actor"};
constexpr StringView ActorMiscCategories[] = {"Cooking", "Input", "Replication"};
constexpr StringView ActorStreamingCategories[] = {"Actor Streaming", "Data Layers", "HLOD"};
constexpr StringView AudioCategories[] = {"Audio",      "Sound", "Sounds", "MetaSound",
                                          "MetaSounds", "SFX",   "Music",  "VO"};
constexpr StringView PawnGeneralCategories[] = {"Pawn", "Camera"};
constexpr StringView ComponentMiscCategories[] = {"Asset User Data", "Cooking", "Tags"};
constexpr StringView SceneComponentGeneralCategories[] = {"Transform", "Mobility"};
constexpr StringView PrimitiveComponentGeneralCategories[] = {"Materials"};
constexpr StringView PrimitiveComponentLODCategories[] = {"HLOD", "LOD"};
constexpr StringView PrimitiveComponentMiscCategories[] = {"Navigation"};
constexpr StringView PrimitiveComponentPhysicsCategories[] = {"Collision", "Physics"};
constexpr StringView PrimitiveComponentRenderingCategories[] = {
    "Lighting",     "Light Bake", "Materials",         "Mobile",         "Ray Tracing",
    "Path Tracing", "Rendering",  "Texture Streaming", "Virtual Texture"};
constexpr StringView MeshComponentGeneralCategories[] = {"Mesh"};
constexpr StringView MeshComponentRenderingCategories[] = {"Material Parameters", "Mesh Painting"};
constexpr StringView StaticMeshComponentGeneralCategories[] = {"Static Mesh"};
constexpr StringView LightComponentBaseGeneralCategories[] = {"Light"};
constexpr StringView LightComponentBaseRenderingCategories[] = {"Light", "Light Function",
                                                                "Light Profiles"};
constexpr StringView LightComponentMiscCategories[] = {"Performance"};
constexpr StringView LightComponentRenderingCategories[] = {"Distance Field Shadows",
                                                            "Light Shafts"};
constexpr StringView DirectionalLightComponentRenderingCategories[] = {"Atmosphere And Cloud",
                                                                       "Cascaded Shadow Maps"};
constexpr StringView SkyLightComponentGeneralCategories[] = {"Sky Light"};
constexpr StringView SkyLightComponentRenderingCategories[] = {"Atmosphere And Cloud",
                                                               "Distance Field Ambient Occlusion"};
constexpr StringView PlayerStartGeneralCategories[] = {"Object"};
constexpr StringView ShapeComponentGeneralCategories[] = {"Shape"};
constexpr StringView BillboardComponentRenderingCategories[] = {"Sprite"};
constexpr StringView SkinnedMeshComponentAnimationCategories[] = {"Skeletal Mesh", "Deformer"};
constexpr StringView SkinnedMeshComponentMiscCategories[] = {"Optimization"};
constexpr StringView SkeletalMeshComponentAnimationCategories[] = {"Animation", "Animation Rig",
                                                                   "Leader Pose Component"};
constexpr StringView SkeletalMeshComponentPhysicsCategories[] = {"Clothing"};
constexpr StringView SkeletalMeshAnimationCategories[] = {"Skin Weights"};
constexpr StringView CharacterMovementCategories[] = {"Camera", "Character", "Pawn"};
constexpr StringView CharacterMovementComponentMovementCategories[] = {
    "Character Movement",
    "Character Movement (General Settings)",
    "Character Movement (Networking)",
    "Character Movement (Rotation Settings)",
    "Character Movement: Avoidance",
    "Character Movement: Custom Movement",
    "Character Movement: Flying",
    "Character Movement: Gravity",
    "Character Movement: Jumping / Falling",
    "Character Movement: MovementMode",
    "Character Movement: Physics Interaction",
    "Character Movement: Swimming",
    "Character Movement: Walking",
    "Root Motion"};
constexpr StringView CharacterMovementComponentPhysicsCategories[] = {"Root Motion"};
constexpr StringView WorldSettingsStreamingCategories[] = {"World Streaming", "Foliage"};
constexpr StringView PostProcessComponentGeneralCategories[] = {"Post Process Volume"};
constexpr StringView PostProcessComponentRenderingCategories[] = {"Rendering Features"};
constexpr StringView PostProcessComponentColorGradingCategories[] = {"Color Grading"};
constexpr StringView PostProcessComponentFilmCategories[] = {"Film", "Film Grain"};
constexpr StringView PostProcessComponentGlobalIlluminationCategories[] = {"Global Illumination"};
constexpr StringView PostProcessComponentLensCategories[] = {"Lens"};
constexpr StringView PostProcessComponentPathTracingCategories[] = {"Path Tracing"};
constexpr StringView PostProcessComponentReflectionsCategories[] = {"Reflections"};
constexpr StringView VirtualTextureVolumeComponentRenderingCategories[] = {"Rendering",
                                                                           "Virtual Texture"};
constexpr StringView VirtualTextureVolumeComponentGeneralCategories[] = {"Transform From Bounds"};
constexpr StringView CameraComponentCameraOptionsCategories[] = {"Camera Options"};
constexpr StringView CameraComponentCameraCategories[] = {"Camera Settings", "Camera"};
constexpr StringView CameraComponentPostProcessCategories[] = {"Post Process"};
constexpr StringView CinematicCameraComponentCurrentCameraSettingsCategories[] = {
    "Current Camera Settings"};
constexpr StringView TerrainSplineSegmentRenderingCategories[] = {
    "Virtual Texture", "Mesh", "Terrain Spline Meshes", "Terrain Spline Mesh Entry", "Rendering"};
constexpr StringView TerrainSplinePointRenderingCategories[] = {"Virtual Texture", "Mesh",
                                                                "Rendering"};

constexpr InspectorCategorySection DefaultSections[] = {
    {.type = "Object",
     .section = "General",
     .name = GeneralText,
     .categories = ObjectGeneralCategories},
    {.type = "Actor", .section = "Actor", .name = ActorText, .categories = ActorActorCategories},
    {.type = "Actor", .section = "Misc", .name = MiscText, .categories = ActorMiscCategories},
    {.type = "Actor",
     .section = "Streaming",
     .name = StreamingText,
     .categories = ActorStreamingCategories},
    {.type = "Actor", .section = "Audio", .name = AudioText, .categories = AudioCategories},
    {.type = "Pawn",
     .section = "General",
     .name = GeneralText,
     .categories = PawnGeneralCategories},
    {.type = "Component",
     .section = "Misc",
     .name = MiscText,
     .categories = ComponentMiscCategories},
    {.type = "Component", .section = "Audio", .name = AudioText, .categories = AudioCategories},
    {.type = "SceneComponent",
     .section = "General",
     .name = GeneralText,
     .categories = SceneComponentGeneralCategories},
    {.type = "PrimitiveComponent",
     .section = "General",
     .name = GeneralText,
     .categories = PrimitiveComponentGeneralCategories},
    {.type = "PrimitiveComponent",
     .section = "LOD",
     .name = LODText,
     .categories = PrimitiveComponentLODCategories},
    {.type = "PrimitiveComponent",
     .section = "Misc",
     .name = MiscText,
     .categories = PrimitiveComponentMiscCategories},
    {.type = "PrimitiveComponent",
     .section = "Physics",
     .name = PhysicsText,
     .categories = PrimitiveComponentPhysicsCategories},
    {.type = "PrimitiveComponent",
     .section = "Rendering",
     .name = RenderingText,
     .categories = PrimitiveComponentRenderingCategories},
    {.type = "MeshComponent",
     .section = "General",
     .name = GeneralText,
     .categories = MeshComponentGeneralCategories},
    {.type = "MeshComponent",
     .section = "Rendering",
     .name = RenderingText,
     .categories = MeshComponentRenderingCategories},
    {.type = "StaticMeshComponent",
     .section = "General",
     .name = GeneralText,
     .categories = StaticMeshComponentGeneralCategories},
    {.type = "StaticMeshComponent",
     .section = "Misc",
     .name = MiscText,
     .categories = PrimitiveComponentMiscCategories},
    {.type = "LightComponentBase",
     .section = "General",
     .name = GeneralText,
     .categories = LightComponentBaseGeneralCategories},
    {.type = "LightComponentBase",
     .section = "Rendering",
     .name = RenderingText,
     .categories = LightComponentBaseRenderingCategories},
    {.type = "LightComponent",
     .section = "Misc",
     .name = MiscText,
     .categories = LightComponentMiscCategories},
    {.type = "LightComponent",
     .section = "Rendering",
     .name = RenderingText,
     .categories = LightComponentRenderingCategories},
    {.type = "DirectionalLightComponent",
     .section = "Rendering",
     .name = RenderingText,
     .categories = DirectionalLightComponentRenderingCategories},
    {.type = "SkyLightComponent",
     .section = "General",
     .name = GeneralText,
     .categories = SkyLightComponentGeneralCategories},
    {.type = "SkyLightComponent",
     .section = "Rendering",
     .name = RenderingText,
     .categories = SkyLightComponentRenderingCategories},
    {.type = "PlayerStart",
     .section = "General",
     .name = GeneralText,
     .categories = PlayerStartGeneralCategories},
    {.type = "ShapeComponent",
     .section = "General",
     .name = GeneralText,
     .categories = ShapeComponentGeneralCategories},
    {.type = "BillboardComponent",
     .section = "Rendering",
     .name = RenderingText,
     .categories = BillboardComponentRenderingCategories},
    {.type = "SkinnedMeshComponent",
     .section = "General",
     .name = GeneralText,
     .categories = MeshComponentGeneralCategories},
    {.type = "SkinnedMeshComponent",
     .section = "Animation",
     .name = AnimationText,
     .categories = SkinnedMeshComponentAnimationCategories},
    {.type = "SkinnedMeshComponent",
     .section = "Misc",
     .name = MiscText,
     .categories = SkinnedMeshComponentMiscCategories},
    {.type = "SkeletalMeshComponent",
     .section = "Animation",
     .name = AnimationText,
     .categories = SkeletalMeshComponentAnimationCategories},
    {.type = "SkeletalMeshComponent",
     .section = "Physics",
     .name = PhysicsText,
     .categories = SkeletalMeshComponentPhysicsCategories},
    {.type = "SkeletalMesh",
     .section = "Animation",
     .name = AnimationText,
     .categories = SkeletalMeshAnimationCategories},
    {.type = "Character",
     .section = "Movement",
     .name = MovementText,
     .categories = CharacterMovementCategories},
    {.type = "CharacterMovementComponent",
     .section = "Movement",
     .name = MovementText,
     .categories = CharacterMovementComponentMovementCategories},
    {.type = "CharacterMovementComponent",
     .section = "Physics",
     .name = PhysicsText,
     .categories = CharacterMovementComponentPhysicsCategories},
    {.type = "CapsuleComponent",
     .section = "Actor",
     .name = ActorText,
     .categories = ShapeComponentGeneralCategories},
    {.type = "WorldSettings",
     .section = "Streaming",
     .name = StreamingText,
     .categories = WorldSettingsStreamingCategories},
    {.type = "PostProcessComponent",
     .section = "General",
     .name = GeneralText,
     .categories = PostProcessComponentGeneralCategories},
    {.type = "PostProcessComponent",
     .section = "Rendering",
     .name = RenderingText,
     .categories = PostProcessComponentRenderingCategories},
    {.type = "PostProcessComponent",
     .section = "ColorGrading",
     .name = ColorGradingText,
     .categories = PostProcessComponentColorGradingCategories},
    {.type = "PostProcessComponent",
     .section = "Film",
     .name = FilmText,
     .categories = PostProcessComponentFilmCategories},
    {.type = "PostProcessComponent",
     .section = "GlobalIllumination",
     .name = GlobalIlluminationText,
     .categories = PostProcessComponentGlobalIlluminationCategories},
    {.type = "PostProcessComponent",
     .section = "Lens",
     .name = LensText,
     .categories = PostProcessComponentLensCategories},
    {.type = "PostProcessComponent",
     .section = "PathTracing",
     .name = PathTracingText,
     .categories = PostProcessComponentPathTracingCategories},
    {.type = "PostProcessComponent",
     .section = "Reflections",
     .name = ReflectionsText,
     .categories = PostProcessComponentReflectionsCategories},
    {.type = "VirtualTextureVolumeComponent",
     .section = "Rendering",
     .name = RenderingText,
     .categories = VirtualTextureVolumeComponentRenderingCategories},
    {.type = "VirtualTextureVolumeComponent",
     .section = "General",
     .name = GeneralText,
     .categories = VirtualTextureVolumeComponentGeneralCategories},
    {.type = "CameraComponent",
     .section = "CameraOptions",
     .name = CameraOptionsText,
     .categories = CameraComponentCameraOptionsCategories},
    {.type = "CameraComponent",
     .section = "Camera",
     .name = CameraText,
     .categories = CameraComponentCameraCategories},
    {.type = "CameraComponent",
     .section = "PostProcess",
     .name = PostProcessText,
     .categories = CameraComponentPostProcessCategories},
    {.type = "CinematicCameraComponent",
     .section = "CurrentCameraSettings",
     .name = CurrentCameraSettingsText,
     .categories = CinematicCameraComponentCurrentCameraSettingsCategories},
    {.type = "TerrainSplineSegment",
     .section = "Physics",
     .name = PhysicsText,
     .categories = PrimitiveComponentPhysicsCategories},
    {.type = "TerrainSplineSegment",
     .section = "Rendering",
     .name = RenderingText,
     .categories = TerrainSplineSegmentRenderingCategories},
    {.type = "TerrainSplinePoint",
     .section = "Physics",
     .name = PhysicsText,
     .categories = PrimitiveComponentPhysicsCategories},
    {.type = "TerrainSplinePoint",
     .section = "Rendering",
     .name = RenderingText,
     .categories = TerrainSplinePointRenderingCategories},
};

} // namespace

Result<void> RegisterDefaultSections(InspectorClassLayouts& layouts) noexcept {
    return layouts.RegisterSections(InspectorDefaultLayoutsOwner, DefaultSections);
}

} // namespace rocks::editor
