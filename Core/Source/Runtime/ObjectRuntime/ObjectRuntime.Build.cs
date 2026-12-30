using Rocks.Build;
using Rocks.Build.Rules;

// Object, Registry, GC and reflection runtime (UE CoreUObject counterpart).
public sealed class ObjectRuntime : CoreModuleRules
{
    protected override string ModuleName => "ObjectRuntime";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Shared PCH: modules that reach ObjectRuntime (object layer modules and the test executables) use this header instead of Core's
    // (Docs/Design/UnityBuildPch.ko.md section 8.4). It includes Core/CoreSharedPch.h and the stable headers the object layer shares.
    protected override string? SharedPchHeader => "Object/ObjectSharedPch.h";

    // Serialization: field codecs (FieldCodec.h and GeneratedFieldCodec.h) use the Archive and Record formats
    // (Docs/Design/ReflectionFoundations.ko.md section 6.4).
    // Localization: rocks::Text field values (Docs/Design/ReflectionExtensions.ko.md section 13).
    // ModuleLoader: ModuleTypeRegistrations implements the module loader's type registrar (Docs/Design/ModuleLoader section 3.10).
    protected override string[] PublicDependencies => ["MetaSchema", "Serialization", "Localization", "ModuleLoader"];

    // Not used by the public headers, so dependents do not see them (Docs/Design/BuildTargets section 3.5 BS3b).
    // ContentHashing: property bag layout ids are BLAKE3 hashes of the descriptor list (Docs/Design/StateTree/02-PropertyBag.ko.md
    // section 2.5 SRD12).
    protected override string[] PrivateDependencies => ["Task", "ContentHashing"];
}
