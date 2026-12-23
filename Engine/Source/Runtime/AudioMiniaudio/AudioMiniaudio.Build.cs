using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Audio output and microphone capture device backends on miniaudio's low-level device API (Docs/Design/AudioSystem sections 3.34 and
// 3.57.45.7): MiniaudioOutput implements AudioOutputBackend and MiniaudioCapture AudioCaptureBackend (WASAPI, Core Audio, AAudio or OpenSL ES),
// and the module lifetime object puts their factories and the platform microphone permission into the host's AudioOutputBackendRegistry and
// AudioCaptureBackendRegistry services. ClientOnly (AD24, Docs/Design/BuildTargets section 3.3): dedicated servers have no audio device, so Server
// targets leave it out and Runtime modules must not depend on it. It is the only Rocks module that uses the Miniaudio third-party library, which has
// process global state (BuildTargets section 3.8 BD29).
public sealed class AudioMiniaudio : EngineModuleRules
{
    protected override string ModuleName => "AudioMiniaudio";

    protected override ModuleType ModuleType => ModuleType.ClientOnly;

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "Audio"];

    // miniaudio headers stay private to this module; ModuleLoader for the module lifetime object's host services.
    protected override string[] PrivateDependencies => ["Miniaudio", "ModuleLoader", "PlatformBase"];

    // macOS builds miniaudio with MA_NO_RUNTIME_LINKING (run-time dlopen of the frameworks fails notarization), so the frameworks are linked here.
    // Platform folders (Docs/Design/AudioSystem sections 3.50.8 and 3.57.45.7): Private/Win64 holds the Windows device watcher
    // (IMMNotificationClient, ole32) and the Windows microphone permission, Private/Generic the device watcher of every other platform,
    // Private/Android the RECORD_AUDIO permission and the audio focus (JNI over the Launch activity layer, section 3.62.6),
    // Private/IOS the audio session that also serves as the audio focus (section 3.62.7), Private/NoAudioFocus and Private/NoAudioSession
    // their empty versions for every other platform and Private/Apple the AVCaptureDevice permission (Objective-C++, AVFoundation).
    public override NativeModuleInput Configure(BuildContext context)
    {
        bool windows = context.Platform == NativePlatform.Windows;
        bool android = context.Platform == NativePlatform.Android;
        bool ios = context.Platform == NativePlatform.IOS;
        bool apple = ios || context.Platform == NativePlatform.MacOS;
        string[] excluded =
        [
            .. windows ? new[] { "Generic" } : ["Win64"],
            .. android ? Array.Empty<string>() : ["Android"],
            .. android || ios ? new[] { "NoAudioFocus" } : [],
            ios ? "NoAudioSession" : "IOS",
            .. apple ? Array.Empty<string>() : ["Apple"]
        ];
        NativeModuleInput input = base.Configure(context);
        return input with
        {
            Sources = input.Sources
                .Where(source => !excluded.Any(folder =>
                    source.Replace('\\', '/').Contains($"/Private/{folder}/", StringComparison.Ordinal)))
                .ToArray(),
            // The Android permission reads the activity lifecycle marks and posts to the UI thread (launch::android).
            // AudioFocus.java: the audio focus listener is a Java interface.
            AndroidJavaDirectory = android ? context.PathInRoot($"{ModuleDirectory}/Private/Android/Java") : null,
            PrivateDependencies = android ? [.. input.PrivateDependencies, "Launch"] : input.PrivateDependencies,
            // iOS: miniaudio's AVAudioSession backend (MiniaudioGlue.m) also needs AVFoundation and Foundation, and the audio session watches
            // UIApplicationDidBecomeActive (UIKit); both Apple platforms use AVFoundation for the microphone permission.
            Frameworks = context.Platform switch
            {
                NativePlatform.MacOS => ["CoreFoundation", "CoreAudio", "AudioToolbox", "Foundation", "AVFoundation"],
                NativePlatform.IOS => ["CoreFoundation", "Foundation", "AudioToolbox", "AVFoundation", "UIKit"],
                _ => []
            },
            SystemLibraries = windows ? ["ole32"] : []
        };
    }
}
