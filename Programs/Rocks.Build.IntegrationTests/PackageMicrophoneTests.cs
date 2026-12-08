using Rocks.Build.Cli;

namespace Rocks.Build.IntegrationTests;

// 마이크 묶음 규칙 opt-in 시험이다(Docs/Design/AudioSystem 3.57.45.7·3.57.45.8절). AndroidPackage.Microphone이 manifest에 RECORD_AUDIO
// 권한과 required="false" 마이크 기능을 넣고, 끄면 넣지 않는다. IosPackage.MicrophoneUsageDescription이 Info.plist
// NSMicrophoneUsageDescription을 넣고(XML 이스케이프), 비거나 null이면 넣지 않는다.
internal static class PackageMicrophoneTests
{
    private const string RecordAudio = "<uses-permission android:name=\"android.permission.RECORD_AUDIO\" />";
    private const string MicrophoneFeature = "<uses-feature android:name=\"android.hardware.microphone\" android:required=\"false\" />";
    private const string UsageKey = "<key>NSMicrophoneUsageDescription</key>";

    public static void Run()
    {
        AndroidManifestOptIn();
        IosPlistOptIn();
        Console.WriteLine("PASS package microphone opt-ins: 2 groups");
    }

    private static void AndroidManifestOptIn()
    {
        string plain = AndroidPackager.Manifest(new AndroidPackage("com.rocks.fixture"), "Game", 26, 34);
        Require(!plain.Contains("RECORD_AUDIO", StringComparison.Ordinal), "manifest declares RECORD_AUDIO without Microphone");
        Require(!plain.Contains("android.hardware.microphone", StringComparison.Ordinal),
            "manifest declares the microphone feature without Microphone");

        string microphone = AndroidPackager.Manifest(new AndroidPackage("com.rocks.fixture", Microphone: true), "Game", 26, 34);
        Require(microphone.Contains("\n    " + RecordAudio + "\n", StringComparison.Ordinal), "manifest lacks the RECORD_AUDIO line");
        Require(microphone.Contains("\n    " + MicrophoneFeature + "\n", StringComparison.Ordinal),
            "manifest lacks the optional microphone feature line");
        // 권한 줄은 application 앞(manifest 자식)이다.
        Require(microphone.IndexOf(RecordAudio, StringComparison.Ordinal) < microphone.IndexOf("<application", StringComparison.Ordinal),
            "RECORD_AUDIO is not a manifest child");
        _ = System.Xml.Linq.XDocument.Parse(microphone);
    }

    private static void IosPlistOptIn()
    {
        var version = new EngineVersion(1, 2, 3);
        string plain = IosPackager.InfoPlist(new IosPackage("com.rocks.fixture"), "Game", simulator: true, version);
        Require(!plain.Contains(UsageKey, StringComparison.Ordinal), "Info.plist has NSMicrophoneUsageDescription without a description");
        string blank = IosPackager.InfoPlist(new IosPackage("com.rocks.fixture", MicrophoneUsageDescription: "  "), "Game", true, version);
        Require(!blank.Contains(UsageKey, StringComparison.Ordinal), "Info.plist has NSMicrophoneUsageDescription for a blank description");

        string described = IosPackager.InfoPlist(
            new IosPackage("com.rocks.fixture", MicrophoneUsageDescription: "Voice chat & <loopback>"), "Game", true, version);
        Require(described.Contains(UsageKey + "\n<string>Voice chat &amp; &lt;loopback&gt;</string>", StringComparison.Ordinal),
            "Info.plist lacks the escaped NSMicrophoneUsageDescription value");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
