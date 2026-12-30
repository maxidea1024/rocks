using UnrealBuildTool;

public class UeUiParityDump : ModuleRules
{
	public UeUiParityDump(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "Slate", "SlateCore", "Json", "InputCore", "ApplicationCore" });
	}
}
