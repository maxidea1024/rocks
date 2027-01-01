using Rocks.Tooling.Checks;

namespace Rocks.ToolTests;

// self 시험 중 다른 모듈의 함수 주소를 담은 상수 정책(modular-constant-address, Docs/Design/BuildTargets 3.8절 BS8d8)의 양성·음성이다.
internal static partial class SelfTests
{
    private static void RegisterModularConstantPolicy(TestSuite suite, Options options)
    {
        suite.Add("Policy.RepositoryModularConstantAddresses", () => NoFailures(PolicyChecks.ModularConstantAddresses(options.Root)));
        suite.Add("Policy.ModularConstantAddressControls", () =>
        {
            const string user = "Engine/Source/Runtime/User/Private/User.cpp";
            const string userHeader = "Engine/Source/Runtime/User/Public/User/Table.h";
            const string userPrivateHeader = "Engine/Source/Runtime/User/Private/Table.h";
            const string userTests = "Engine/Source/Runtime/User/Tests/UserTests.cpp";
            const string ownerTests = "Engine/Source/Runtime/Owner/Tests/OwnerTests.cpp";
            const string other = "&GeneratedType<Other>::Schema";
            const string own = "&GeneratedType<Own>::Schema";
            (string Label, string Path, string Body, bool Valid)[] cases =
            [
                // 다른 모듈의 주소를 담은 상수다.
                ("constexpr variable", user, $"constexpr auto Table = {other};", false),
                ("constinit variable", user, $"constinit SchemaFn table = {other};", false),
                ("static constexpr member", user, $"struct Holder {{\n    static constexpr SchemaFn Table = {other};\n}};", false),
                ("constexpr array", user, $"constexpr Entry Table[] = {{{{1, nullptr}}, {{2, {other}}}}};", false),
                ("array without an equals sign", user, $"inline constexpr Entry Table[]{{{{2, {other}}}}};", false),
                ("template type", user, $"constexpr Array<Entry, 1> Table{{{other}}};", false),
                ("local constant", user, $"void Use() {{\n    constexpr auto local = {other};\n}}", false),
                ("local constant after a block", user, $"void Use() {{\n    if (a) {{ b(); }}\n    constexpr auto local = {other};\n}}", false),
                ("lambda called where written", user,
                    $"constexpr auto Table = [] {{\n    Entry entry;\n    entry.schema = {other};\n    return entry;\n}}();", false),
                ("conditional expression", user, $"constexpr Entry Table = Ready ? Entry{{1}} : Entry{{2, {other}}};", false),
                ("block in a called lambda", user,
                    $"constexpr auto Table = [] {{\n    Entry entry;\n    if (Ready) {{ {{ entry.schema = {other}; }} }}\n    return entry;\n}}();", false),
                ("called lambda in parentheses", user, $"constexpr auto Table = ([]() noexcept(true) {{ return {other}; }})();", false),
                ("no address operator", user, "constexpr SchemaFn Table = GeneratedType<Other>::Schema;", false),
                ("bound template", user, "constexpr auto Table = &GeneratedType<Curve9<float>>::Schema;", false),
                ("plugin test of the plugin's type", "Engine/Plugins/Group/Plug/Source/Plug/Tests/PlugTests.cpp",
                    "constexpr auto Table = &GeneratedType<PlugType>::Schema;", false),
                ("qualified names", user, "constexpr auto Table = &::rocks::GeneratedType<::rocks::Other>::Schema;", false),
                ("line breaks", user, "constexpr auto Table =\n    &GeneratedType<\n        Other>::Schema;", false),
                ("another exported function", user, "constexpr auto Table = &GeneratedType<Other>::Register;", false),
                ("enum", user, "constexpr auto Table = &GeneratedType<Mode>::Schema;", false),
                ("bound Core type", user, "constexpr auto Table = &GeneratedType<Vec9>::Schema;", false),
                ("own type in a public header", userHeader, $"inline constexpr auto Table = {own};", false),
                ("module test of the module's type", userTests, $"constexpr auto Table = {own};", false),

                // 같은 이미지의 주소이거나, 상수 초기값이 아니다.
                ("own type", user, $"constexpr auto Table = {own};", true),
                ("own type in a private header", userPrivateHeader, $"inline constexpr auto Table = {own};", true),
                ("type of another test", ownerTests, "constexpr auto Table = &GeneratedType<Fixture>::Schema;", true),
                ("TypeOf", user, "constexpr auto Table = &TypeOf<Other>;", true),
                ("inline id", user, "constexpr auto Table = &GeneratedType<Other>::Id;", true),
                ("call", user, "constexpr bool Same = &GeneratedType<Other>::Schema() == nullptr;", true),
                ("const table", userHeader, $"inline const Entry Table[] = {{{{2, {other}}}}};", true),
                ("local after a constexpr function", user, $"constexpr int One() {{ return 1; }}\nconst Entry Table{{{other}}};", true),
                ("statement after a local constant", user, $"void Use() {{\n    constexpr int one = 1;\n    Add({other});\n}}", true),
                ("if constexpr", user, $"void Use() {{\n    if constexpr (Ready) Add({other});\n}}", true),
                ("constexpr function body", user, $"constexpr SchemaFn Get() {{ return {other}; }}", true),
                ("lambda that is not called", user, $"constexpr auto Get = [] {{ return {other}; }};", true),
                ("lambda with parameters that is not called", user, $"constexpr auto Get = [](int a) noexcept -> SchemaFn {{ return {other}; }};", true),
                ("own type of a plugin", "Engine/Plugins/Group/Plug/Source/Plug/Private/Plug.cpp",
                    "constexpr auto Table = &GeneratedType<PlugType>::Schema;", true),
                ("constexpr lambda for a const variable", user, $"const auto Table = []() constexpr {{ return {other}; }}();", true),
                ("argument after a constexpr lambda", user, $"void Use() {{\n    Add([](int x) constexpr {{ return x; }}, {other});\n}}", true),
                ("default argument", user, $"constexpr Entry Make(SchemaFn f = {other}) {{ return {{f}}; }}", true),
                ("default argument of a lambda", user, $"constexpr auto Get = [](SchemaFn f = {other}) {{ return f; }};", true),
                ("constructor initializer", user, $"struct Holder {{\n    constexpr Holder() : f({other}) {{}}\n}};", true),
                ("constructor body", user, $"struct Holder {{\n    constexpr Holder() : a{{1}} {{ Add({other}); }}\n}};", true),
                ("constrained constexpr function", user,
                    $"template <class T> constexpr SchemaFn Get() requires C<T> {{ return {other}; }}", true),
                ("dependent type", user, "template <class T> constexpr auto Table = &GeneratedType<T>::Schema;", true),
                ("comment and literal", user, $"// constexpr auto A = {other};\nconst char* text = \"constexpr auto A = {other};\";", true),
            ];
            foreach ((string label, string path, string body, bool valid) in cases)
            {
                using TemporaryDirectory temporary = new();
                temporary.Write("Engine/Source/Runtime/Owner/Owner.Build.cs", "\n");
                temporary.Write("Engine/Source/Runtime/User/User.Build.cs", "\n");
                temporary.Write("Engine/Source/Runtime/Owner/Public/Owner/Other.h",
                    "ROCKS_STRUCT(Version = Number(1))\nstruct [[nodiscard]] ROCKS_OWNER_API Other {};\nROCKS_ENUM()\nenum class Mode : uint8 { A };\n" +
                    "ROCKS_STRUCT(Binds = \"rocks::Vec9\", Atomic)\nstruct Vec9Mirror {};\n" +
                    "ROCKS_STRUCT(Binds = \"rocks::Curve9<float>\")\nstruct Curve9Mirror {};\n");
                temporary.Write("Engine/Plugins/Group/Plug/Source/Plug/Plug.Build.cs", "\n");
                temporary.Write("Engine/Plugins/Group/Plug/Source/Plug/Private/PlugType.h", "ROCKS_STRUCT()\nstruct PlugType {};\n");
                temporary.Write("Engine/Source/Runtime/User/Public/User/Own.h", "ROCKS_STRUCT()\nstruct Own {};\n");
                temporary.Write("Engine/Source/Runtime/User/Tests/Fixture.h", "ROCKS_CLASS()\nclass Fixture : public Object {};\n");
                const string prefix = "#include <Owner/Other.h>\n\n";
                temporary.Write(path, prefix + body + "\n");
                IReadOnlyList<CheckFailure> failures = PolicyChecks.ModularConstantAddresses(temporary.Root);
                string text = prefix + body;
                int line = 1 + text[..Math.Max(text.IndexOf("GeneratedType", StringComparison.Ordinal), 0)].Count(character => character == '\n');
                Verify.That(valid
                        ? failures.Count == 0
                        : failures.Count == 1 && failures[0].Rule == "modular-constant-address" && failures[0].Path == path && failures[0].Line == line,
                    $"modular constant address: {label} (expected line {line})\n{string.Join('\n', failures)}");
            }
        });
    }
}
