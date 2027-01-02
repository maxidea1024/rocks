#include <EditorViewport/EditorViewportVisualization.h>

namespace rocks::editor {

namespace editor_viewport_visualization {

using Kind = EditorViewportVisualizationKind;

constexpr EditorViewportVisualizationItem DistanceFieldItems[] = {
    {EditorViewportVisualization::Of(render::DistanceFieldVisualization::Mesh),
     Loc("EditorViewport.Visualization.DistanceFieldMesh", "Mesh Distance Fields"),
     Loc("EditorViewport.Visualization.DistanceFieldMeshToolTip",
         "Draws the distance field of each mesh")},
    {EditorViewportVisualization::Of(render::DistanceFieldVisualization::Global),
     Loc("EditorViewport.Visualization.DistanceFieldGlobal", "Global Distance Field"),
     Loc("EditorViewport.Visualization.DistanceFieldGlobalToolTip",
         "Draws the distance field merged around the camera")},
};

constexpr EditorViewportVisualizationItem RadiaItems[] = {
    {EditorViewportVisualization::Of(render::RadiaVisualization::Scene),
     Loc("EditorViewport.Visualization.RadiaScene", "Radia Scene"),
     Loc("EditorViewport.Visualization.RadiaSceneToolTip",
         "Draws the lighting Radia reads for indirect light")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::SurfaceCache),
     Loc("EditorViewport.Visualization.RadiaSurfaceCache", "Surface Cache"),
     Loc("EditorViewport.Visualization.RadiaSurfaceCacheToolTip",
         "Marks surfaces without a card in yellow and surfaces not captured yet in pink")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::GeometryNormals),
     Loc("EditorViewport.Visualization.RadiaGeometryNormals", "Geometry Normals"),
     Loc("EditorViewport.Visualization.RadiaGeometryNormalsToolTip",
         "Draws the normals of the distance fields")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::CardPlacement),
     Loc("EditorViewport.Visualization.RadiaCardPlacement", "Card Placement"),
     Loc("EditorViewport.Visualization.RadiaCardPlacementToolTip",
         "Draws the boxes of the surface cache cards over the scene")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::CardWeights),
     Loc("EditorViewport.Visualization.RadiaCardWeights", "Card Weights"),
     Loc("EditorViewport.Visualization.RadiaCardWeightsToolTip",
         "Draws a color for each blended card and its texel grid")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::Albedo),
     Loc("EditorViewport.Visualization.RadiaAlbedo", "Albedo"),
     Loc("EditorViewport.Visualization.RadiaAlbedoToolTip", "Draws the captured base color")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::Normals),
     Loc("EditorViewport.Visualization.RadiaNormals", "Normals"),
     Loc("EditorViewport.Visualization.RadiaNormalsToolTip", "Draws the captured normals")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::Emissive),
     Loc("EditorViewport.Visualization.RadiaEmissive", "Emissive"),
     Loc("EditorViewport.Visualization.RadiaEmissiveToolTip", "Draws the captured emissive color")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::DirectLighting),
     Loc("EditorViewport.Visualization.RadiaDirectLighting", "Direct Lighting"),
     Loc("EditorViewport.Visualization.RadiaDirectLightingToolTip",
         "Draws the direct light of the surface cache")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::DirectLightingUpdates),
     Loc("EditorViewport.Visualization.RadiaDirectLightingUpdates", "Direct Lighting Updates"),
     Loc("EditorViewport.Visualization.RadiaDirectLightingUpdatesToolTip",
         "Shows how long ago the direct light was updated, from white through red to blue")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::IndirectLighting),
     Loc("EditorViewport.Visualization.RadiaIndirectLighting", "Indirect Lighting"),
     Loc("EditorViewport.Visualization.RadiaIndirectLightingToolTip",
         "Draws the indirect light of the surface cache")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::IndirectLightingUpdates),
     Loc("EditorViewport.Visualization.RadiaIndirectLightingUpdates", "Indirect Lighting Updates"),
     Loc("EditorViewport.Visualization.RadiaIndirectLightingUpdatesToolTip",
         "Shows how long ago the indirect light was updated, from white through red to blue")},
    {EditorViewportVisualization::Of(render::RadiaVisualization::RadiosityFrames),
     Loc("EditorViewport.Visualization.RadiaRadiosityFrames", "Radiosity Frames"),
     Loc("EditorViewport.Visualization.RadiaRadiosityFramesToolTip",
         "Shows how many frames the indirect light has accumulated")},
};

constexpr EditorViewportVisualizationItem PolyteItems[] = {
    {EditorViewportVisualization::Of(render::PolyteVisualization::Overview),
     Loc("EditorViewport.Visualization.PolyteOverview", "Overview"),
     Loc("EditorViewport.Visualization.PolyteOverviewToolTip", "Draws every kind as a tile")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::Mask),
     Loc("EditorViewport.Visualization.PolyteMask", "Mask"),
     Loc("EditorViewport.Visualization.PolyteMaskToolTip", "Shows Polyte pixels in green")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::Fallback),
     Loc("EditorViewport.Visualization.PolyteFallback", "Fallback Reasons"),
     Loc("EditorViewport.Visualization.PolyteFallbackToolTip",
         "Colors the meshes Polyte did not draw by the reason")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::Triangles),
     Loc("EditorViewport.Visualization.PolyteTriangles", "Triangles"),
     Loc("EditorViewport.Visualization.PolyteTrianglesToolTip", "Draws a color for each triangle")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::Clusters),
     Loc("EditorViewport.Visualization.PolyteClusters", "Clusters"),
     Loc("EditorViewport.Visualization.PolyteClustersToolTip", "Draws a color for each cluster")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::Groups),
     Loc("EditorViewport.Visualization.PolyteGroups", "Groups"),
     Loc("EditorViewport.Visualization.PolyteGroupsToolTip",
         "Draws a color for each cluster group")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::Pages),
     Loc("EditorViewport.Visualization.PolytePages", "Pages"),
     Loc("EditorViewport.Visualization.PolytePagesToolTip",
         "Draws a color for each streaming page")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::AssemblyParts),
     Loc("EditorViewport.Visualization.PolyteAssemblyParts", "Assembly Parts"),
     Loc("EditorViewport.Visualization.PolyteAssemblyPartsToolTip",
         "Draws a color for each part of an assembled mesh")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::Instances),
     Loc("EditorViewport.Visualization.PolyteInstances", "Instances"),
     Loc("EditorViewport.Visualization.PolyteInstancesToolTip", "Draws a color for each instance")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::Overdraw),
     Loc("EditorViewport.Visualization.PolyteOverdraw", "Overdraw"),
     Loc("EditorViewport.Visualization.PolyteOverdrawToolTip",
         "Shows how many triangles cover each pixel")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::RasterMode),
     Loc("EditorViewport.Visualization.PolyteRasterMode", "Raster Mode"),
     Loc("EditorViewport.Visualization.PolyteRasterModeToolTip",
         "Shows clusters rasterized by compute in blue and by the hardware in orange")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::RasterBins),
     Loc("EditorViewport.Visualization.PolyteRasterBins", "Raster Bins"),
     Loc("EditorViewport.Visualization.PolyteRasterBinsToolTip",
         "Draws a color for each material that moves or cuts the surface")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::ShadingBins),
     Loc("EditorViewport.Visualization.PolyteShadingBins", "Shading Bins"),
     Loc("EditorViewport.Visualization.PolyteShadingBinsToolTip",
         "Draws a color for each material shading bin")},
    {EditorViewportVisualization::Of(render::PolyteVisualization::MaterialCount),
     Loc("EditorViewport.Visualization.PolyteMaterialCount", "Material Count"),
     Loc("EditorViewport.Visualization.PolyteMaterialCountToolTip",
         "Draws a color for the number of material ranges in each cluster")},
};

constexpr EditorViewportVisualizationItem LayeredItems[] = {
    {EditorViewportVisualization::Of(render::LayeredVisualization::Properties),
     Loc("EditorViewport.Visualization.LayeredProperties", "Surface Properties"),
     Loc("EditorViewport.Visualization.LayeredPropertiesToolTip",
         "Writes the stored values of the surface under the pointer")},
    {EditorViewportVisualization::Of(render::LayeredVisualization::ClosureCount),
     Loc("EditorViewport.Visualization.LayeredClosureCount", "Closure Count"),
     Loc("EditorViewport.Visualization.LayeredClosureCountToolTip",
         "Colors each pixel by the number of its closures")},
    {EditorViewportVisualization::Of(render::LayeredVisualization::ByteCount),
     Loc("EditorViewport.Visualization.LayeredByteCount", "Bytes per Pixel"),
     Loc("EditorViewport.Visualization.LayeredByteCountToolTip",
         "Colors each pixel by the bytes its surface uses")},
    {EditorViewportVisualization::Of(render::LayeredVisualization::StorageKind),
     Loc("EditorViewport.Visualization.LayeredStorageKind", "Storage"),
     Loc("EditorViewport.Visualization.LayeredStorageKindToolTip",
         "Draws a color for each way a surface is stored")},
    {EditorViewportVisualization::Of(render::LayeredVisualization::Closures),
     Loc("EditorViewport.Visualization.LayeredClosures", "Separate Closures"),
     Loc("EditorViewport.Visualization.LayeredClosuresToolTip",
         "Draws the share of each closure as a tile")},
};

constexpr EditorViewportVisualizationItem RaySceneItems[] = {
    {EditorViewportVisualization::Of(render::RaySceneVisualization::Normals),
     Loc("EditorViewport.Visualization.RaySceneNormals", "Normals"),
     Loc("EditorViewport.Visualization.RaySceneNormalsToolTip",
         "Draws the normals of the triangles the camera rays hit")},
    {EditorViewportVisualization::Of(render::RaySceneVisualization::Instances),
     Loc("EditorViewport.Visualization.RaySceneInstances", "Instances"),
     Loc("EditorViewport.Visualization.RaySceneInstancesToolTip",
         "Draws a color for each instance")},
    {EditorViewportVisualization::Of(render::RaySceneVisualization::Triangles),
     Loc("EditorViewport.Visualization.RaySceneTriangles", "Triangles"),
     Loc("EditorViewport.Visualization.RaySceneTrianglesToolTip",
         "Draws a color for each triangle")},
    {EditorViewportVisualization::Of(render::RaySceneVisualization::Distance),
     Loc("EditorViewport.Visualization.RaySceneDistance", "Distance"),
     Loc("EditorViewport.Visualization.RaySceneDistanceToolTip",
         "Shows how far the camera rays travel")},
    {EditorViewportVisualization::Of(render::RaySceneVisualization::Masks),
     Loc("EditorViewport.Visualization.RaySceneMasks", "Section Kinds"),
     Loc("EditorViewport.Visualization.RaySceneMasksToolTip",
         "Shows opaque sections in gray, masked in green and translucent in blue, with back faces "
         "tinted red")},
    {EditorViewportVisualization::Of(render::RaySceneVisualization::SurfaceDiffuse),
     Loc("EditorViewport.Visualization.RaySceneSurfaceDiffuse", "Diffuse Color at Hits"),
     Loc("EditorViewport.Visualization.RaySceneSurfaceDiffuseToolTip",
         "Shows the diffuse color of the materials where the camera rays hit")},
    {EditorViewportVisualization::Of(render::RaySceneVisualization::SurfaceSpecular),
     Loc("EditorViewport.Visualization.RaySceneSurfaceSpecular", "Specular Color at Hits"),
     Loc("EditorViewport.Visualization.RaySceneSurfaceSpecularToolTip",
         "Shows the specular color of the materials where the camera rays hit")},
    {EditorViewportVisualization::Of(render::RaySceneVisualization::SurfaceRoughness),
     Loc("EditorViewport.Visualization.RaySceneSurfaceRoughness", "Roughness at Hits"),
     Loc("EditorViewport.Visualization.RaySceneSurfaceRoughnessToolTip",
         "Shows the roughness of the materials where the camera rays hit")},
    {EditorViewportVisualization::Of(render::RaySceneVisualization::SurfaceNormal),
     Loc("EditorViewport.Visualization.RaySceneSurfaceNormal", "Material Normals at Hits"),
     Loc("EditorViewport.Visualization.RaySceneSurfaceNormalToolTip",
         "Shows the normals the materials give where the camera rays hit")},
    {EditorViewportVisualization::Of(render::RaySceneVisualization::SurfaceEmissive),
     Loc("EditorViewport.Visualization.RaySceneSurfaceEmissive", "Emissive Color at Hits"),
     Loc("EditorViewport.Visualization.RaySceneSurfaceEmissiveToolTip",
         "Shows the light the materials give off where the camera rays hit")},
};

constexpr EditorViewportVisualizationItem VirtualShadowItems[] = {
    {EditorViewportVisualization::Of(render::VirtualShadowVisualization::Detail),
     Loc("EditorViewport.Visualization.VirtualShadowDetail", "Shadow Detail"),
     Loc("EditorViewport.Visualization.VirtualShadowDetailToolTip",
         "Draws a color for the clipmap level or mip each pixel reads, with the page borders")},
    {EditorViewportVisualization::Of(render::VirtualShadowVisualization::Cache),
     Loc("EditorViewport.Visualization.VirtualShadowCache", "Cached Pages"),
     Loc("EditorViewport.Visualization.VirtualShadowCacheToolTip",
         "Shows cached shadow pages in green, pages redrawn for moving objects in blue and pages "
         "drawn again in red")},
};

// UE View Modes 메뉴의 차례다(Ray Tracing Debug, Nanite, Lumen, Substrate, Virtual Shadow Map).
constexpr EditorViewportVisualizationMenu Menus[] = {
    {Kind::RayScene, Loc("EditorViewport.Visualization.RayScene", "Ray Scene Visualization"),
     Loc("EditorViewport.Visualization.RaySceneToolTip",
         "Select a mode for ray tracing scene visualization"),
     Span<const EditorViewportVisualizationItem>(RaySceneItems)},
    {Kind::Polyte, Loc("EditorViewport.Visualization.Polyte", "Polyte Visualization"),
     Loc("EditorViewport.Visualization.PolyteToolTip", "Select a mode for Polyte visualization"),
     Span<const EditorViewportVisualizationItem>(PolyteItems)},
    {Kind::DistanceField,
     Loc("EditorViewport.Visualization.DistanceField", "Distance Field Visualization"),
     Loc("EditorViewport.Visualization.DistanceFieldToolTip",
         "Select a mode for distance field visualization"),
     Span<const EditorViewportVisualizationItem>(DistanceFieldItems)},
    {Kind::Radia, Loc("EditorViewport.Visualization.Radia", "Radia Visualization"),
     Loc("EditorViewport.Visualization.RadiaToolTip", "Select a mode for Radia visualization"),
     Span<const EditorViewportVisualizationItem>(RadiaItems)},
    {Kind::Layered, Loc("EditorViewport.Visualization.Layered", "Layered Surface Visualization"),
     Loc("EditorViewport.Visualization.LayeredToolTip",
         "Select a mode for layered surface visualization"),
     Span<const EditorViewportVisualizationItem>(LayeredItems)},
    {Kind::VirtualShadow,
     Loc("EditorViewport.Visualization.VirtualShadow", "Virtual Shadow Visualization"),
     Loc("EditorViewport.Visualization.VirtualShadowToolTip",
         "Select a mode for virtual shadow map visualization"),
     Span<const EditorViewportVisualizationItem>(VirtualShadowItems)}};

} // namespace editor_viewport_visualization

Span<const EditorViewportVisualizationMenu> EditorViewportVisualizationMenus() noexcept {
    return Span<const EditorViewportVisualizationMenu>(editor_viewport_visualization::Menus);
}

const EditorViewportVisualizationItem*
FindEditorViewportVisualization(const EditorViewportVisualization& visualization) noexcept {
    for (const EditorViewportVisualizationMenu& menu : EditorViewportVisualizationMenus()) {
        for (const EditorViewportVisualizationItem& item : menu.items) {
            if (item.visualization == visualization) {
                return &item;
            }
        }
    }

    return nullptr;
}

void ApplyEditorViewportVisualization(const EditorViewportVisualization& visualization,
                                      render::ViewDesc& view) noexcept {
    const auto valueOf = [&visualization](EditorViewportVisualizationKind kind) noexcept {
        return visualization.kind == kind ? visualization.value : uint8{0};
    };
    view.distanceFieldVisualization = static_cast<render::DistanceFieldVisualization>(
        valueOf(EditorViewportVisualizationKind::DistanceField));
    view.radiaVisualization =
        static_cast<render::RadiaVisualization>(valueOf(EditorViewportVisualizationKind::Radia));
    view.polyteVisualization =
        static_cast<render::PolyteVisualization>(valueOf(EditorViewportVisualizationKind::Polyte));
    view.layeredVisualization = static_cast<render::LayeredVisualization>(
        valueOf(EditorViewportVisualizationKind::Layered));
    view.raySceneVisualization = static_cast<render::RaySceneVisualization>(
        valueOf(EditorViewportVisualizationKind::RayScene));
    view.virtualShadowVisualization = static_cast<render::VirtualShadowVisualization>(
        valueOf(EditorViewportVisualizationKind::VirtualShadow));
}

} // namespace rocks::editor
