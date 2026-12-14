using UnrealBuildTool;

public class UeUiParityDumpEditorTarget : TargetRules
{
	public UeUiParityDumpEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("UeUiParityDump");
	}
}
