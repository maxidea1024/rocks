using Rocks.Build.Rules;

// md4c (MIT license): CommonMark markdown parser with the GitHub table, strikethrough, task list and autolink extensions for the
// UI markdown view (Docs/Design/UiToolkit/28-Markdown.ko.md section 28.1). The ThirdParty.json in the same folder is the single
// source of sources, licenses and file hashes.
public sealed class Md4c : ThirdPartyModuleRules
{
    protected override string ModuleName => "Md4c";
}
