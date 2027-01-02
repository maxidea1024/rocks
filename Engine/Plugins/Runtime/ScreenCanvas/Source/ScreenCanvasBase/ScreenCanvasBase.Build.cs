using Rocks.Build;
using Rocks.Build.Rules;

// What Sparks sees of the screen canvas (Docs/Design/ScreenCanvas.ko.md chapter 12): the component a script derives from and the values it draws
// with. Runtime, so that dedicated servers compile and load the same scripts; the ScreenCanvas module (ClientOnly) does the drawing. No UI
// dependency. Generated headers are <ScreenCanvasBase/<Header>.generated.h>, and the identity spec is ScreenCanvasBase.rocksids.json.
public sealed class ScreenCanvasBase : PluginModuleRules
{
    protected override string ModuleName => "ScreenCanvasBase";

    protected override UnityMode Unity => UnityMode.On;

    // CoreTypeBindings: reflection of the math fields. Font, Material and Texture: the assets a script draws. Gameplay: the player a screen belongs to. World: the component and world subsystem bases.
    protected override string[] PublicDependencies => ["Core", "CoreTypeBindings", "Font", "Gameplay", "Material", "ObjectRuntime", "Texture", "World"];

    // ModuleLoader: the module object offers ScreenCanvasComponentList in the World subsystem catalog.
    protected override string[] PrivateDependencies => ["ModuleLoader"];
}
