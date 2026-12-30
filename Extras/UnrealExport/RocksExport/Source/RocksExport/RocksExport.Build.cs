// Unreal Engine module rules for the RocksExport editor plugin (Docs/Design/UnrealExchange section 11.1 in the Rocks repository).
// Dependencies are added in the stage that uses them: UX1b needs the asset registry, the content browser menu and JSON parsing for
// its self tests; UX2a adds ImageCore (texture source mip images); UX3a adds MeshDescription, StaticMeshDescription and MeshBuilder
// (static mesh source and the UE prepared copy); UX7a adds SkeletalMeshDescription (skin weights and morph targets); UX10a adds the
// clothing modules and SkeletalMeshEditor (clothing section bindings, and the golden content helper that makes clothing data the
// way the skeletal mesh editor does); UX13a adds Landscape (grass types); AB8a adds Persona (the blend space analysis settings are defined there); IK7a adds IKRig, and
// IKRigEditor for the golden content helper that edits a rig the way the IK rig editor does; CTR13a adds the ControlRig and
// RigVM modules (the hierarchy, the graphs and the node upgrade), AnimationCore for the Euler transform
// values and ControlRigEditor for the self test that makes rigs with the asset factory.

using UnrealBuildTool;

public class RocksExport : ModuleRules
{
	public RocksExport(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimationCore",
				"AssetRegistry",
				"ClothingSystemEditorInterface",
				"ClothingSystemRuntimeCommon",
				"ClothingSystemRuntimeInterface",
				"ContentBrowser",
				"ControlRig",
				"ControlRigDeveloper",
				"ControlRigEditor",
				"Core",
				"CoreUObject",
				"DesktopPlatform",
				"Engine",
				"IKRig",
				"IKRigEditor",
				"ImageCore",
				"Json",
				"Landscape",
				"MaterialBaking",
				"MeshBuilder",
				"MeshDescription",
				"Persona",
				"PhysicsCore",
				"Projects",
				"RHI",
				"RigVM",
				"RigVMDeveloper",
				"SkeletalMeshDescription",
				"SkeletalMeshEditor",
				"Slate",
				"SlateCore",
				"StaticMeshDescription",
				"ToolMenus",
				"UnrealEd",
			});
	}
}
