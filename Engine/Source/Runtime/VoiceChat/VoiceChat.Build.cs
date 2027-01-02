using Rocks.Build;
using Rocks.Build.Rules;

// Voice chat core without network transport (Docs/Design/AudioSystem section 3.69): the voice packet format, the sender that turns microphone PCM
// into packets, the receiver that orders, delays and conceals packets for an AudioGenerator, and the codec interface. The Opus implementation lives
// in the ClientOnly module AudioOpus and registers itself in VoiceCodecRegistry, so dedicated servers may link this module to validate the packets
// they relay.
public sealed class VoiceChat : EngineModuleRules
{
    protected override string ModuleName => "VoiceChat";

    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "Audio"];
}
