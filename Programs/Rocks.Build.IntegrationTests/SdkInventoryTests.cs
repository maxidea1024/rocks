using Rocks.Build.Cli;

namespace Rocks.Build.IntegrationTests;

// SDK 파일 목록 시험이다(Docs/Design/RocksStrata 30.7절 — 개정 11). 목록은 SDK 뿌리 아래 파일의 상대 경로이고, manifest 파일과
// SDK Strata가 실행 중 쓰는 Engine/Saved·Engine/Intermediate 아래는 빠진다. 이름이 비슷한 다른 폴더(Engine/SavedData)와
// 다른 깊이의 같은 이름(Engine/Content/Saved)은 그대로 목록에 든다.
internal static class SdkInventoryTests
{
    public static void Run()
    {
        string sdk = Path.Combine(Path.GetTempPath(), "Rocks sdk inventory " + Guid.NewGuid().ToString("N"));
        try
        {
            Touch(sdk, "rocks-sdk.json");
            Touch(sdk, "Tools/Rocks.Build.Cli/Rocks.Build.Cli.exe");
            Touch(sdk, "Engine/Content/Saved/Kept.rasset");
            Touch(sdk, "Engine/SavedData/Kept.txt");
            Touch(sdk, "Engine/Saved/AssetTrash/Session.lock");
            Touch(sdk, "Engine/Intermediate/AssetNuggets/03/Nugget.rnug");

            var inventory = InstalledSdk.Inventory(sdk);
            string[] expected = ["Engine/Content/Saved/Kept.rasset", "Engine/SavedData/Kept.txt", "Tools/Rocks.Build.Cli/Rocks.Build.Cli.exe"];
            Require(inventory.SetEquals(expected),
                "SDK inventory is " + string.Join(", ", inventory.Order(StringComparer.Ordinal)) + "; expected " + string.Join(", ", expected));
            Console.WriteLine("PASS SDK inventory skips the runtime write folders");
        }
        finally
        {
            Directory.Delete(sdk, recursive: true);
        }
    }

    private static void Touch(string root, string relative)
    {
        string path = Path.Combine(root, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, "");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
