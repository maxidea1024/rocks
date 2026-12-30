namespace Rocks.Build;

/// <summary>native 엔진 단계 하나의 이름과 벽시계 시간이다(<see cref="NativeBuildResult.Phases"/> — 빌드 증거 native.* 단계).</summary>
public sealed record NativeBuildPhase(string Name, TimeSpan Duration);
