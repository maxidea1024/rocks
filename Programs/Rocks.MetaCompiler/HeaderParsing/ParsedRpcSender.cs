namespace Rocks.MetaCompiler;

/// <summary><c>ROCKS_RPC_SENDER(name, Class::Function)</c> 하나다(<see cref="Line"/>은 표지 줄).</summary>
internal sealed record ParsedRpcSender(string Name, string Rpc, int Line);
