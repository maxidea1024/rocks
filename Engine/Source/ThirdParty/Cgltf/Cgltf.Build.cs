using Rocks.Build.Rules;

// cgltf 1.15 (MIT): glTF 2.0 parser. The manifest pins the upstream source and license.
public sealed class Cgltf : ThirdPartyModuleRules
{
    protected override string ModuleName => "Cgltf";
}
