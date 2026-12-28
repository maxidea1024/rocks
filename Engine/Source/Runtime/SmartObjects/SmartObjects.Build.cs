using Rocks.Build;
using Rocks.Build.Rules;

// Smart object module (Docs/Design/SmartObject chapters 3 to 5, CR47): the UE SmartObjectsModule counterpart. It holds the definition asset
// (slots, tag policies, behavior definitions, selection conditions), the immutable SmartObjectTemplate built from it, the world subsystem that
// finds, claims and releases slots, and the component that makes an actor a smart object. Generated headers are
// <SmartObjects/*.generated.h>, module registration is rocks::generated::SmartObjects::RegisterModuleTypes (called by RegisterSmartObjectsTypes),
// and the identity spec is SmartObjects.rocksids.json.
public sealed class SmartObjects : EngineModuleRules
{
    protected override string ModuleName => "SmartObjects";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime and CoreTypeBindings: the reflected asset and slot classes (Vec3d, Rotator). AssetRuntime: the Asset base. Tags: tag sets and
    // queries. World: the Actor context data of the selection conditions. WorldConditions: the condition expressions. PropertyBinding: the
    // stored paths of the definition parameter bindings.
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "AssetRuntime", "Tags", "World", "WorldConditions", "PropertyBinding"];

    // Ai: the nav agent of a slot user. Config: the default policies of new definitions and the CVars. ContentHashing: the persistent ids of
    // collection objects. EngineAssets: the loader of component definition assets. ObjectSerialization: the
    // temporary definition copy that parameters are written to. Gameplay: the tags of an actor. GameplayDebugger: the smart object category (Docs/Design/GameplayDebugger section 4.4). SpatialIndex: the index of smart object bounds. WorldIntegration: the editor
    // selection that the drawing components follow (Docs/Design/SmartObject section 8.3).
    protected override string[] PrivateDependencies => ["Ai", "Config", "ContentHashing", "EngineAssets", "Gameplay", "GameplayDebugger", "ObjectSerialization", "SpatialIndex", "WorldIntegration"];
}
