using Rocks.Build;
using Rocks.Build.Rules;

// Save game layer (Docs/Design/SaveGame.ko.md): slot names, the .sav file format and the slot store that keeps a backup of the last
// good save (stage SV1), and the SaveData object class with its conversion to and from save content (stage SV2). Later stages add the
// engine subsystem with the ordered request queue (SV3) and world state (SV5). Script access lives in a separate bridge module, not here.
public sealed class SaveGame : EngineModuleRules
{
    protected override string ModuleName => "SaveGame";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime for the SaveData class. Generated headers are <SaveGame/<Header>.generated.h>, module registration is
    // rocks::generated::SaveGame::RegisterModuleTypes (called by RegisterSaveGameTypes), and the identity spec is SaveGame.rocksids.json.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime"];

    // Compression: Zstd save content. ContentHashing: the BLAKE3 content hash that finds damaged files.
    // ObjectSerialization: the object graph that stores the fields.
    protected override string[] PrivateDependencies => ["Compression", "ContentHashing", "ObjectSerialization"];
}
