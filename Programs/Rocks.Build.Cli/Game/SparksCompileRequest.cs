using Rocks.Build.Rules;

namespace Rocks.Build.Cli;

/// <summary>
/// Sparks 컴파일 단계 하나의 입력이다(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.86절 e2-D1).
/// <list type="bullet">
/// <item><c>Project</c>: 게임 프로젝트 폴더. 그 아래의 <c>SparksPackage.json5</c> 뿌리가 컴파일 입력이다.</item>
/// <item><c>Output</c>: 게임 출력 폴더. 관리 출력은 <c>&lt;Output&gt;/Sparks/</c> 아래이고 게임 schema는 <c>&lt;Output&gt;/Metadata/</c>다. 사전은
/// <c>&lt;Project&gt;/Intermediate/Sparks/</c>다(32.89절).</item>
/// <item><c>Sdk</c>: 설치 SDK 뿌리(패키지 찾기가 그 아래로 내려가지 않는다).</item>
/// <item><c>Tool</c>: SparksCli 실행 파일. <c>EngineSchema</c>: 그 빌드 변형의 엔진 binding schema 폴더.</item>
/// <item><c>EditorSave</c>: 편집기 저장 경로(<c>sparks</c> 명령)면 참이다. 게임 schema 폴더가 없으면 오류이고 리터럴 사전을 쓴다.</item>
/// <item><c>IssueIds</c>: 발급 대기 ID를 발급하는가(Release가 아닌 구성 — e2-D6).</item>
/// <item><c>KeepLocals</c>: 디버거가 볼 지역 변수를 블록 끝까지 남기는가(Release가 아닌 구성 — SparksDebugger 3절 DB-D6).</item>
/// <item><c>Json</c>: 표준 출력을 JSON Lines로 쓰는가(<c>--format json</c> — 36-EI6f4.ko.md 32.114절 b-D3).</item>
/// <item><c>RetireIds</c>: compile 앞에 은퇴할 <c>&lt;kind&gt;:&lt;키&gt;</c> 항목(b-D4). 비었거나 null이면 은퇴하지 않는다.</item>
/// <item><c>Kind</c>: 게임 타깃의 종류. Client·Server면 그 실행 파일이 돌리지 않는 코드를 뺀다(<see cref="SparksCompileRunner.StripSide"/>).
/// 편집기 저장 경로는 Game·Editor 타깃만 다룬다(빼지 않는다).</item>
/// <item><c>Declarations</c>: 실행 파일이 source eval을 담아 선언 묶음이 필요한가(<see cref="ScriptPolicies.AllowsEval"/> — SparksRelease 8.1절).</item>
/// </list>
/// </summary>
internal sealed record SparksCompileRequest(string Project, string Output, string Sdk, string Tool, string EngineSchema, bool EditorSave, bool IssueIds,
    bool KeepLocals, bool Json = false, IReadOnlyList<string>? RetireIds = null, TargetType Kind = TargetType.Game,
    bool Declarations = false);
