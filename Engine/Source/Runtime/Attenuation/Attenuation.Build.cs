using Rocks.Build;
using Rocks.Build.Rules;

// Distance attenuation by shape (Docs/Design/InputActions section 10.2, stage IA12a): how strong something placed in the world is at a
// point, for a sphere, capsule, box or cone and six distance curves. Sounds (EngineAudio) and haptic effects (InputActions, Gameplay) share
// it, as they share FBaseAttenuationSettings in Unreal Engine. Generated headers are <Attenuation/*.generated.h>, module registration is
// rocks::RegisterAttenuationTypes, and the identity spec is Attenuation.rocksids.json.
public sealed class Attenuation : EngineModuleRules
{
    protected override string ModuleName => "Attenuation";

    protected override UnityMode Unity => UnityMode.On;

    // Audio: the distance curves (EvaluateDistanceAttenuation). It is plain math on Core without a device, and servers link it already.
    // CoreTypeBindings: the reflected Vec3 of the shape extents. Curves: the custom distance curve. ObjectRuntime: reflection.
    protected override string[] PublicDependencies => ["Core", "CoreTypeBindings", "Curves", "ObjectRuntime", "Audio"];
}
