## 39. 에디터 에셋 원천 셸 연결(ES 상세 설계)

상태: 개정 15(2026-12-15 — ES4b 묶음 순서 정정: 바깥 묶음 → Sync → 안쪽 묶음, boot도 셸 snapshot 묶음 안, 실패 알림 코드, ShellTryout이 원천을 봄). 개정 14(2026-12-15 — ES4a 리뷰 반영: 시작은 알림 서비스가 붙은 뒤, 실패 경로 시험). 개정 13(2026-12-15 — ES4a 구현 맞춤: 알림 부가 글, 생성 인자, 시험 이름). 개정 12(2026-12-15 — ES4 세부: ES4a 셸 원천·ES4b Tryout 설정 문맥과 EngineAssets, STD218). 개정 11(2026-12-15 — ES3 리뷰 반영: 원천 모드 채택 확인·같이 줄 수 없는 옵션·실행 이름·F1 텍스처 목록 한계). 개정 10(2026-12-15 — ES3 구현 맞춤: Sandbox 원천 감싸개 `SandboxEditorSource`와 `EditorSource` 폴더). 개정 9(2026-12-15 — ES3 확인 결과: 프로젝트 프로필의 OpenGL 미리보기, 쇼케이스 경로 찾기는 에셋 관리자, 실패 확인은 `--graphics=metal`). 개정 8(2026-12-15 — ES3 타깃: Game 타깃 Sandbox에는 에디터 데이터가 없어 원천 모드는 Program 타깃 `SandboxSource`). 개정 7(2026-12-15 — ES2 리뷰 반영: 미리보기 backend 판정·기술자 없음 판정·로그 정보·잠금 저장 안 함·시험 보강). 개정 6(2026-12-15 — ES3 세부: Engine 전 Start·auto backend·Release). 개정 5(2026-12-15 — ES2 구현 맞춤: desc `sourceAllocator`, `EditorAssetSourceProjectOptions`, 로그 문구, 시험 나눔). 개정 4(2026-12-15 — DB 잠금은 호스트가 원천 `Initialize` 동안만 잡는다). 개정 3(2026-12-15 — ES2 세부: 등록 칸 struct·머티리얼 재료 함수·엔진 설정 디렉터리 칸·단계 이름, ES3 세부: 쇼케이스 쿠킹 찾기 건너뛰기·host bridge 자리). 개정 2(2026-12-15 — 설계 리뷰 반영: Tryout Engine에 EngineAssets가 없음, 쿠커 타입 등록, 설정 문맥, 셸 자리·Tick 자리, 구독자는 Start 때만, 등록 함수 주입, Sandbox 단계를 Strata 앞으로). 개정 1(2026-12-15 — 첫 설계).

에디터 에셋 원천(`EditorAssetSource` — AssetSystem 22장, SP-AS5)은 런타임 세션이 AS5e까지 만들었다. 원천을 실제로 만드는 호스트는 아직 없다. 그래서 머티리얼 셰이더 묶음 구독자(`EditorSourceMaterialBundles` — MaterialSystem 11.6절 MDS-2)는 붙을 곳이 없다. 이 장은 다음을 정한다.

- Sandbox와 Strata 셸이 같이 쓰는 원천 호스트 모듈.
- 원천만 쓰는 hook 표·쿠킹 처리기 표와 머티리얼 구독자 붙이기.
- Sandbox 원천 모드(MaterialSystem 11.6절 MDS-4 끝 시험의 실행 자리).
- Strata 셸의 시작·프레임·종료 순서와 Tryout Engine의 에셋 읽기.

37장 ST9b4의 "셸이 원천을 만들어 서비스로 올리고 셸 프레임마다 `Tick`" 부분은 이 장의 ES4가 먼저 한다.

### 39.1 확인한 사실

- UE 5.8: 에디터는 쿠킹하지 않은 패키지를 바로 읽는다. 텍스처·셰이더 같은 파생 데이터만 비동기로 빌드하고 Game 스레드가 완료를 거둔다(AssetSystem 22.1절, 22.4.2절 "UE 대응"). Rocks는 에디터 안에서도 쿠킹 결과를 읽으므로(22장 EPS1) 원천을 만드는 호스트가 따로 필요하다. UE에 1:1 대응 클래스는 없다.
- Rocks:
  1. 원천 설정(`EditorAssetSourceConfig`)이 요구하는 것: TypeRegistry·이름 pool·파일 시스템·`ProjectLayout`·셸 `AssetIndex`·셸이 쥔 `AssetDatabaseLock`·hook 표·처리기 표·`NuggetCache`·scheduler·scratch·호스트 프로필·`CookSettings`·`EngineContentSettings`·장치 backend 이름과 형식·Registry 문맥·설정 디렉터리 둘(22.4절 5). 설정은 모두 빌린 view다.
  2. 쿠킹 명령(`asset-cook`, AssetCommandlets `AssetCookCommandlet.cpp` 575–800행)은 같은 재료를 차례로 연다.
     - 세션 타입 등록기가 붙은 상태에서 `AssetCooker` 모듈을 싣는다. 그래야 TargetProfile·CookSettings·EngineContentSettings 리플렉션 타입이 세션 Registry에 들어간다.
     - `ReadTargetProfile`·`ReadCookSettings`·`ReadEngineContentSettings`(`CookConfigContext`) → `ReadNuggetCacheSettings`·`NuggetCache::Open` → 프로젝트 `Engine` 설정 층을 넣은 설정 문맥(`ApplyProjectEngineSettings`) → 처리기 표 등록(`DefaultCookProcessor`가 fallback) → `CookWorkScheduler`.
  3. `ReadHostTargetProfile`(TargetProfiles)은 `TargetProfileContext`·`TargetProfileFailure`를 받는다. CookConfig 쪽 감싸개는 `ReadTargetProfile`(id)뿐이고, 실패 변환은 `ToCookConfigField`·`ToCookConfigFile`이다.
  4. 제품 쿠킹 처리기 묶음(`ProductCookProcessors`·`RegisterProductCookProcessors`)은 `Programs/Commandlet/Private/Common/ProductAssetSetup.h`에 있다. 등록 함수는 머티리얼 처리기를 프로세스 전역 원천 `MaterialCookShaderBundles()`에 `MaterialCookRunBinding`으로 건다.
     - 전역 원천을 쓰는 곳은 쿠킹 산출물 단계(`ShaderLibraryCookStage`)뿐이다. 전역 원천은 한 번에 binding 하나만 받는다(둘째는 Busy).
     - 처리기·rebuilder·실행 안 표는 전역 원천을 보지 않는다. 원천 쿠킹에는 산출물 단계가 없다. 구독자는 `CollectMaterialShaderBundles`에 자기 binding을 넘긴다.
     - 처리기 등록은 설정 문맥이 null이면 실패한다(물리·navigation 설정).
     - ES1(5fdc75781)이 이 묶음을 Developer 모듈 `ProductCookProcessors`로 옮겼고, 전역 binding은 명령 실행 파일의 `CommandletCookProcessors`에 남았다.
  5. 제품 hook 묶음은 Developer 모듈 `ProductAssetHooks`(`RegisterProductTypeHooks`)다.
  6. AS5f(준비 스레드)는 설계만 있다(ac919ff9d). `EditorAssetSourceConfig::prepareMode`가 아직 없어서 원천은 `Tick` 안에서 쿠킹한다(`Inline`). `Thread`가 되면 hook 표·처리기 표·처리기 인스턴스는 원천 전용이어야 한다(22.4.2절 2). 구독자 desc의 `table`·`rebuilder`도 그 원천 전용 머티리얼 처리기 인스턴스의 것이어야 한다(MaterialSystem 11.6절 개정 136).
  7. 첫 `CreateClient` 뒤의 `AddListener`는 `InvalidArgument`다(22.4절 5). 구독자는 원천을 처음 쓰기 전에만 붙일 수 있다.
  8. `EngineAssetsSubsystem`은 모듈 로더 서비스 표에 `AssetPrepareService`가 있으면 원천 모드가 된다(CVar `asset.editor_source` 기본 참 — 22.4.1절 AS5e2). Engine 설정 문맥(`engine.Settings()`)이 null이면 초기화가 `InvalidArgument`다.
  9. **Tryout Engine에는 EngineAssets가 없다.** `ShellTryout`은 `args.settings = nullptr`(35.13절 7 — Tryout 설정 문맥 후속)로 시작하고 `args.subsystems`는 비어 있다. `TryoutSession`은 조건 없이 Warning("Tryout session {Id} has no editor asset source; asset references stay unloaded")을 남긴다. 그래서 서비스를 올리는 것만으로는 Tryout이 에셋을 읽지 않는다.
  10. Sandbox(`Programs/Sandbox`)는 `--engine` 실행에서 쿠킹 매니페스트가 있을 때만 EngineAssets를 넣는다(`EngineHost.cpp` `RunEngine` — 쿠킹 루트는 `asset.cooked_root`, 쇼케이스 머티리얼은 `Programs/Sandbox/TestContent` 쿠킹). 엔진 셰이더는 비출시 빌드에서 `DevelopmentShaderProvider`가 공급한다. Developer 모듈 의존은 Release 밖으로만 둔다(`Sandbox.Build.cs` `shaderProvider`). Sandbox에는 에셋 세션(타입 세션·`AssetService`·DB 잠금)이 없다.
  11. 셰이더 타입 등록부는 `EngineShaderHost`가 가진다. Sandbox에는 있고 Strata에는 아직 없다(장면 렌더러는 ST9b4).
  12. 장치 backend의 엔진 셰이더 형식은 `EngineShaderFormat(graphics::Backend)`(RenderBase)다. Windows 호스트 프로필(`Engine/Config/TargetProfiles/Windows.json5`)의 backend는 D3D12·D3D11·Vulkan이고 미리보기 backend는 없다. 그래서 OpenGL 장치는 엔진 프로필만으로는 원천 프로필을 만들 수 없다(`MakeEditorSourceProfile` `InvalidArgument`). 프로젝트가 자기 `Config/TargetProfiles/Windows.json5`에 미리보기 backend를 두면 된다 — `Programs/Sandbox/TestContent`는 `previewGraphicsBackends: ["OpenGL"]`(GLES31_PC, Renderer RS8c2)를 둔다(ES3 확인).
  13. 셸 에셋 세션의 Registry 문맥은 고정 상수 `EditorAssetContext`, 명령은 `CommandletAssetContext`다. `EditorAssetSession`은 DB 잠금을 private 칸으로 두고 공개 접근자가 없다. 잠금은 쓰기 범위(`BeginWrite`)와 색인 캐시 flush 동안만 쥔다. 원천은 `Initialize`에서만 `IsHeldFor(layout)`을 본다(22.4절 "원천은 셸이 쥔 잠금 안에서 만든다"). `ShellAssets`에는 이름 pool 접근자가 없다.
  14. 창 집합의 background update는 live resize·OS 끌기 modal 루프의 `RenderNow`에서도 불린다(`UiWindowSet.cpp`). 그린 것이 없으면 다음 프레임까지 최대 1초 잔다.
  15. Sandbox `RunEngine` 순서(ES3 때 확인): 창·입력 큐 → `engine.Initialize`(엔진 묶음·PostEngineInit 모듈이 셰이더 타입 등록 — EngineAssets가 이때 서비스를 보고 준비자를 만든다) → `shaders::Host().Freeze()` → 장치·`ScreenHost`(창 렌더 경로) → `engine.Run`이다. 장치는 Engine 뒤에 만들고, `--graphics=auto`의 backend는 장치를 만들 때 정해진다(`CreateScreenDevice` — Metal → D3D12 → Vulkan → OpenGL ES 차례로 시도). `ShaderTypeRegistry`는 Freeze 전에도 `Find`가 된다(선형 탐색). EngineAssets 원천 모드 Initialize는 기다리지 않는다(준비자만 만든다).
  16. Sandbox 타깃은 Game이라 `ROCKS_WITH_EDITOR_DATA=0`이다(BuildTargets BD19). 원천이 싣는 쿠킹 모듈(AnimationTools·AudioTools·TextureTools·MeshTools·MaterialCook·PrefabEditor 등)은 EditorOnly 칸을 읽어 에디터 데이터 없이 컴파일되지 않는다(ES3 첫 빌드 — 오류 137개). 모듈 규칙은 타깃 종류를 보지 못한다(`BuildContext`는 플랫폼·구성만이고, 규칙 모음은 타깃과 무관하게 한 번 평가한다 — `RuleLoader.LoadAll`). 한 모듈 폴더를 모듈 규칙 여럿이 가질 수 있다(include 소유 검사가 폴더마다 모듈 묶음을 받는다).
  17. 셸 설정 문맥은 실행 파일(`Programs/RocksStrata` `BootStrataSettings` — 엔진·프로젝트·플랫폼·사용자 층, 명령줄 `--set`, 사람 실행은 hot reload)이 세우는 `HostSettings` 하나이고 프로세스 기본 문맥이다(`HostSettings::Initialize`가 `MakeProcessDefault` — 둘째 `HostSettings`는 그 단계에서 `AlreadyExists`). 그 밖 단계(이름 pool·타입·모듈 설정 등록·파일·기기 특성)는 객체마다 따로라 둘째 문맥도 만들 수 있다. 한 스레드는 여러 문맥의 게임 lane일 수 있고, 명시 묶음(`cvar::SnapshotBinding`)이 없으면 가장 최근에 게시하거나 Sync한 문맥에 묶인다. 명시 묶음이 있으면 Sync가 스레드 묶음을 바꾸지 않고 범위가 끝나면 앞 묶음으로 돌아온다(ConfigContext.h). `EngineAssetsSubsystem::Initialize`는 Engine 설정 문맥이 null이면 `InvalidArgument`다. EditorFramework는 `BootStrataSettings`를 보지 못한다(실행 파일 소스).

### 39.2 결정

| ID | 결정 | 대안 | 상태 |
|---|---|---|---|
| STD211 | **원천 호스트는 Developer 모듈 `EditorAssetSourceHost` 하나다.** Sandbox와 Strata 셸이 같이 쓴다. 호스트가 원천 전용 재료를 열고, 원천을 Initialize하고, 구독자를 붙이고, 서비스를 올린다. 종료 순서도 호스트가 지킨다. 에셋 세션이 없는 호스트(Sandbox)를 위해 프로젝트 에셋 세션을 여는 `EditorAssetSourceProject`도 같은 모듈에 둔다 | 호스트마다 각자 — 순서 규칙(listener는 첫 client 전, 서비스는 Engine 뒤에 내림)을 여러 곳에서 지켜야 한다 | 확정(권장안) |
| STD212 | **제품 쿠킹 처리기 묶음을 Developer 모듈 `ProductCookProcessors`로 옮긴다.** 전역 원천 binding(`MaterialCookRunBinding`)은 옮기지 않고 명령 실행 파일에 남긴다(명령 쪽 감싸개가 공용 등록 뒤 건다). 원천에는 산출물 단계가 없어 전역 binding이 필요 없다. 걸면 같은 프로세스의 다른 쿠킹이 Busy가 된다 | 원천 호스트가 처리기 묶음을 따로 만듦 — 처리기 목록이 두 곳이 된다(공용 기능 중복 금지) | 확정(권장안) |
| STD213 | **원천만 쓰는 hook 표·처리기 표·처리기 인스턴스를 호스트가 따로 만든다.** 등록 함수는 desc의 등록 칸(`AssetTypeHookSetup`·`AssetCookProcessorSetup`과 같은 함수+state 꼴)으로 받는다. 기본값은 제품 등록(`RegisterProductTypeHooks`·`RegisterProductCookProcessors`)이고 시험은 fixture 등록을 준다. 셸의 hook 표·처리기와 표나 인스턴스를 같이 쓰지 않는다. 구독자 desc의 `table`·`rebuilder`·`formats`는 원천 전용 머티리얼 처리기 인스턴스의 것이다(호스트가 그 인스턴스를 찾는 칸도 등록 state가 준다). AS5f가 들어오면 `prepareMode = Thread`를 호스트 한 곳에서 켠다 | 셸 표를 같이 씀 — `Inline`에서는 되지만 `Thread`에서 데이터 경합(22.4.2절 2) | 확정(권장안) |
| STD214 | **머티리얼 구독자는 `Start` 때만 붙인다.** desc의 `shaderTypes`(Freeze된 등록부)가 있으면 붙이고, null이면 붙이지 않고 Info 로그다("Material shader bundles are not supplied by the editor asset source: no shader type registry"). 나중에 붙이는 API는 두지 않는다(첫 client 뒤에는 원천이 받지 않는다 — 39.1절 7). 구독자는 등록부를 `Tick` 안(listener 호출)에서만 읽으므로 등록부는 첫 `Tick` 전에 Freeze돼 있으면 된다(호스트 `Tick`은 Freeze되지 않은 등록부면 Fatal — 계약 위반). Sandbox는 Engine Initialize 전에 부른다(엔진 모듈이 Initialize 동안 셰이더 타입을 등록하고 Freeze는 Run 전이다 — 39.1절 15). Strata는 장면 렌더러(ST9b4) 전까지 등록부가 없어 null로 시작하고, ST9b4가 `Start` 자리를 렌더러 등록부 Freeze 뒤로 옮긴다 | client 0일 때만 되는 나중 붙이기 — Tryout이 한 번이라도 돌면 붙일 수 없는 API라 쓰임이 좁다 | 확정(권장안) |
| STD215 | **시작 실패는 크게 알리고 서비스를 올리지 않는다.** 호스트 `Start`는 단계 이름과 오류를 Error로 남기고 잡은 것을 모두 놓는다. Sandbox 원천 모드는 실패면 종료 코드 1이다(원천 모드를 고른 실행이다). Strata 셸은 알림을 띄우고 계속 뜬다. 원천이 없으면 Tryout은 지금처럼 에셋을 읽지 않고 Warning을 남긴다 | 셸 시작 실패 — 쿠킹 설정 하나가 틀려도 편집기가 뜨지 않는다 | 확정(권장안) |
| STD216 | **원천은 프로젝트가 있는 실행에서만 만든다.** 엔진 전용 실행(프로젝트 없음)과 설정 문맥이 없는 호스트(시험 셸)는 Info 로그 뒤 만들지 않는다. self-test·snapshot·headless 실행도 프로젝트가 있으면 만든다. 쿠킹 루트(`Saved/EditorCooked`)는 파생 데이터라 사용자 파일을 바꾸지 않는 규칙(STD36·STD58)에 걸리지 않는다 | 엔진 전용도 만듦 — 엔진 `Config`의 쿠킹 설정과 엔진 DB 잠금을 따로 다뤄야 한다. Tryout은 프로젝트가 있어야 뜻이 있다 | 확정(권장안) |
| STD217 | **Sandbox 원천 모드는 Program 타깃 `SandboxSource`(`WithEditorData`)에만 있다.** 같은 `Programs/Sandbox` 소스를 두 번째 모듈 규칙 `SandboxSource`(실행 파일 `SandboxSource`)가 컴파일한다. 그 규칙만 `EditorAssetSourceHost`에 의존하고 `SANDBOX_EDITOR_SOURCE=1`이다(비출시·Windows·macOS — 셰이더 공급자와 같은 조건). 두 규칙은 한 함수(`SandboxProgram.Create`)로 만든다. 원천 호스트 헤더를 include하는 구현은 `Programs/Sandbox/EditorSource`(`SandboxEditorSource.cpp`)에 두고 `SandboxSource` 규칙만 그 폴더를 소스에 넣는다. 공용 소스(`EngineHost.cpp`)는 원천 호스트 헤더를 보지 않고 감싸개 헤더 `Private/SandboxEditorSource.h`만 본다(include 검사는 `#if`를 풀지 않고 모듈마다 include를 찾는다 — Game 모듈 `Sandbox`에서 원천 호스트 헤더는 찾을 수 없다). Game 타깃 `Sandbox`는 그대로다(에디터 데이터·원천 모드 없음). 선행 타깃 ShaderCompileWorker도 같다. UE도 쿠킹하지 않은 콘텐츠는 에디터 실행 파일(`-game`)로 돌리고 게임 실행 파일에 에디터 데이터를 넣지 않는다(39.1절 16) | 모듈 규칙이 타깃 종류를 봄(UE `ModuleRules.Target`) — 규칙 모음을 타깃과 무관하게 한 번 평가하고 동반·선행 타깃·프로젝트 파일·SDK가 그 평가를 나눠 써서 빌드 체계 개편이 된다(BuildTargets 후속 후보). Sandbox를 Program으로 바꿈 — Game 타깃 매크로 조합으로 도는 실행 자리를 잃는다 | 확정(권장안) |
| STD218 | **Tryout 설정 문맥은 실행 파일이 세우는 둘째 `HostSettings`다(프로세스 기본 아님).** `HostSettingsOptions::processDefault`(기본 참)를 거짓으로 두면 `MakeProcessDefault`를 부르지 않는다. 셸은 실행 파일이 준 boot 칸(`EditorShellArgs::bootTryoutSettings`)으로 Play마다 만들고 세션 뒤에 놓는다. Tryout Engine 호출은 Tryout 문맥 snapshot 명시 묶음 안에서 돈다(셸 스레드의 셸 묶음을 건드리지 않는다). 35장 STD180 2(Tryout 전용 문맥)를 이것으로 채운다 | 셸 문맥 공유(UE PIE는 GConfig·CVar를 같이 쓴다) — Tryout Engine의 프레임 Sync가 셸 프레임 중간에 셸 값을 바꾸고 Tryout이 끝난 뒤 스레드가 셸 문맥으로 돌아오지 않는다(STD180 2를 버림). Config에 문맥 복제 API — 모듈 설정 등록·파일 층을 다시 하는 것과 같은 일을 새 API로 만든다 | 확정(권장안) |

### 39.3 세부

1. **`ProductCookProcessors` 모듈(ES1 — STD212).**
   - 자리: `Engine/Source/Developer/ProductCookProcessors`. 공개 헤더는 `ProductCookProcessors/ProductCookProcessors.h`(struct와 등록 함수)다. 의존은 지금 `ProductAssetSetup.h`가 include하는 처리기 모듈들이다.
   - 옮기는 것: struct `ProductCookProcessors`(`binding` 칸은 뺀다)와 `RegisterProductCookProcessors(void* state, CookProcessorTable&)`. 등록 순서·물리·navigation 설정·prefab 배치 연결·형식 표 읽기·`SetBundleTable`은 그대로다.
   - 명령 실행 파일: `Programs/Commandlet/Private/Common/CommandletCookProcessors.h/.cpp`의 struct `CommandletCookProcessors`(`ProductCookProcessors processors`, `UniquePtr<MaterialCookRunBinding> binding`)와 `RegisterCommandletCookProcessors(void*, CookProcessorTable&)`다. 공용 등록 뒤 binding이 없으면 만든다. 걸지 못하면 Busy다(지금과 같은 오류). 지금은 binding을 머티리얼 처리기 등록 전에 걸지만 감싸개는 등록 뒤에 건다. 그래서 Busy가 처리기 등록 뒤에 난다. 실패한 명령의 표는 버려지므로 결과는 같다.
   - `ProductAssetSetup.h`·`.cpp`는 지운다. 이 파일을 가리키는 주석(`AssetCommandletSupport.h` 처리기 묶음 설명, `PrefabCook.h`, `PrefabLevelCookTestRig.h`)을 새 자리로 고친다.
2. **`EditorAssetSourceHost` 모듈(ES2 — STD211·STD213·STD214).**
   - 자리: `Engine/Source/Developer/EditorAssetSourceHost`. 의존: EditorAssetSource(AssetRuntime·AssetDatabase·AssetCooker·AssetNugget·TargetProfiles), ProductAssetHooks·ProductCookProcessors·MaterialCook, ModuleLoader, ShaderCore(등록부 형식). 장치 형식 문자열은 호출자가 넘긴다(RenderBase에 의존하지 않는다).
   - Registry 문맥 상수: `EditorAssetSourceContext{0x4544534F55524345ull, 1}`("EDSOURCE"). 셸 `EditorAssetContext`·명령 `CommandletAssetContext`와 다르다(시험이 본다).
   - 공개 형식(한 파일에 클래스 하나):
     - `EditorAssetSourceHostDesc`(모두 빌림 — 호스트보다 오래 산다):
       - `modules`(서비스 표·모듈 싣기), `types`·`names`, `files`(null이면 `PhysicalFileSystem`), `layout`·`index`(호스트 에셋 세션 것), `configRegistry`·`configAccess`(설정 읽기 Registry — 호스트 패키지 집합). DB 잠금은 desc에 없다(8 — 호스트가 잡는다).
       - `engineConfigDirectory`: 비면 `<layout 엔진 디렉터리>/Config`다. 시험은 메모리 파일 시스템의 배치 루트 아래 절대 경로(`<root>/Engine/Config` — 메모리 파일 시스템은 배치 루트 기준으로 파일을 두고 절대 경로로 읽는다)를 준다. 둘 다 없으면 `InvalidArgument`와 Error("The editor asset source has no engine configuration directory for '{Root}'")다. 프로젝트 설정 디렉터리는 늘 `layout.ConfigDirectory()`다.
       - `settings`(처리기가 읽는 설정 문맥 — 물리·navigation), `deviceBackend`(backend 이름)·`deviceShaderFormat`(`EngineShaderFormat` 값), `shaderTypes`(null 허용 — STD214), `platform`(빈 값이면 호스트 플랫폼 — `ReadHostTargetProfile` 인자).
       - `typeHooks`(`EditorAssetSourceHookSetup` — `registerHooks`·`state`): `registerHooks`가 null이면 제품 등록 `RegisterProductTypeHooks`다(STD213).
       - `cookProcessors`(`EditorAssetSourceProcessorSetup` — `registerProcessors`·`state`·`materialParts`): `registerProcessors`가 null이면 호스트가 `ProductCookProcessors`를 소유해 `RegisterProductCookProcessors`로 등록하고, 머티리얼 재료도 그 인스턴스의 `bundles`·`rebuilder`·`formats`다. 시험은 fixture 등록과 state(호출자 소유)를 준다. `materialParts(state)`는 원천 전용 머티리얼 처리기의 `EditorSourceMaterialParts{table, rebuilder, formats}`를 돌려준다. `shaderTypes`가 있는데 fixture 등록에 `materialParts`가 없으면 `InvalidArgument`다.
       - `sourceAllocator`: 원천이 소유하는 메모리의 allocator(`EditorAssetSourceConfig::allocator`)다. null이면 원천 모듈 기본 allocator다. 시험이 실패 주입 allocator를 줄 때만 쓴다.
       - 등록 칸 struct는 AssetCommandlets의 `AssetTypeHookSetup`·`AssetCookProcessorSetup`과 같은 꼴이지만 호스트 모듈에 따로 둔다. 호스트는 명령 모듈에 의존하지 않는다.
     - `EditorAssetSourceHost`: `Start(desc)`·`Tick()`·`HasPendingWork()`·`Stop()`·`IsRunning()`·`Source()`(실행 중일 때만 non-null)·`HasMaterialBundles()`.
   - 호스트가 소유하는 것: 엔진 `Config` 경로 문자열, 장치 형식 배열(원천 설정이 view로 빌린다), `TargetProfile`·`CookSettings`·`EngineContentSettings`, `NuggetCache`, hook 표·등록 토큰, 처리기 state(기본 `ProductCookProcessors`)·`DefaultCookProcessor`·`CookProcessorTable`, `WorkerScheduler`, 원천, 구독자, 서비스.
   - **`Start` 순서**(실패하면 그때까지 잡은 것을 거꾸로 놓고 오류를 돌려준다. 단계 이름을 넣은 Error 로그 "The editor asset source could not start at {Stage} ({Error})". 단계 이름은 차례로 `arguments`·`cooker module`·`configuration`·`nugget cache`·`type hooks`·`cook processors`·`source`·`material bundles`·`service`다):
     1. 인자 검사: 필수 칸(`modules`·`types`·`names`·`layout`·`index`·`configRegistry`·`settings`) null·빈 장치 칸, 이미 실행 중, 엔진 전용 배치는 `InvalidArgument`(STD216 — 호출자가 먼저 거른다). 칸마다 원인 Error를 먼저 남긴다(이미 실행 중은 "The editor asset source is already running" — 실행 중인 원천은 그대로다).
     2. 쿠커 타입: `modules.Load("AssetCooker")`. 호스트 타입 세션의 등록기가 붙어 있어야 설정 struct 타입이 `types`에 들어간다(셸·`EditorAssetSourceProject` 계약). 실패는 그 오류다.
     3. 설정 읽기: `CookConfigContext`(엔진 `<엔진>/Config`, 프로젝트 `layout.ConfigDirectory()`) → 호스트 프로필(`ReadHostTargetProfile` — 같은 칸의 `TargetProfileContext`, 실패는 `ToCookConfigFile`·`ToCookConfigField`로 옮긴다) → `ReadCookSettings` → `ReadEngineContentSettings`. 거부는 실패한 파일·칸을 Error 로그에 넣는다(명령의 `WriteConfigFailure`와 같은 정보): "The editor asset source configuration was rejected: {File}, field {Field} (index {Index}, item {Item}, line {Line}, column {Column}) ({Error})" 뒤 대입 진단마다 "The editor asset source configuration has {Code} at '{Path}': {Message}"다.
     4. 너겟 캐시: `ReadNuggetCacheSettings` → `NuggetCache::Open`. 열었지만 캐시가 꺼졌으면(`OpenError`) Warning("The nugget cache is disabled for the editor asset source ({Error})") 뒤 계속한다(명령과 같다). `Open` 자체가 실패하면 해석한 로컬 경로를 넣은 Error("The nugget cache at '{Path}' could not open for the editor asset source ({Error})")다.
     5. 원천 전용 hook 표와 hook 등록.
     6. 원천 전용 처리기 state(`settings` = desc 설정 문맥)·`DefaultCookProcessor`·`CookProcessorTable`과 처리기 등록.
     7. scheduler: 논리 프로세서 − 2(UI·렌더 lane 몫)개 worker, 상한 `EditorAssetSourceWorkersMax`(64)다. 0이면 scheduler 없이 직렬이다(결과는 같다). 스레드를 띄우지 못하면 Warning("The editor asset source cooks without workers ({Error})") 뒤 직렬로 계속한다. scratch는 모듈 기본 allocator(`SystemAllocator` 계열 — 여러 스레드의 동시 호출을 받는다)다.
     8. 원천 `Initialize`: 호스트가 자기 `AssetDatabaseLock`을 대기 0으로 잡고, Initialize 뒤 바로 놓는다(22.4절 — 원천은 잠금 안에서 만든다. 셸은 쓰기 범위 밖에서 잠금을 쥐지 않는다). 다른 프로세스나 셸 쓰기 범위가 쥐고 있으면 Busy와 Error("Another process uses the asset database of {Root}")다. Initialize 인자는 장치 backend·형식 하나, Registry 문맥은 위 상수, 설정 디렉터리 둘, `cookedBy`는 빈 값(지금 엔진 버전). 장치 backend가 호스트 프로필에 없으면(예: Windows의 OpenGL) 원천이 `InvalidArgument`이고 호스트는 Error에 backend 이름을 넣는다. 판정은 원천 프로필 만들기와 같이 `graphicsBackends`와 `previewGraphicsBackends`를 모두 본다. 원천은 잠금을 `Initialize` 동안만 빌리고 저장하지 않는다(AssetSystem 22.4절).
     9. 구독자: `shaderTypes`가 있으면 `EditorSourceMaterialBundles::TryCreate`(원천 전용 머티리얼 처리기의 `bundles`·`rebuilder`·`formats`, output null) → `AddListener`. 없으면 STD214 Info.
     10. 서비스: `EditorAssetSourceService`를 만들고 `modules.Services().Register<AssetPrepareService>`. 이미 다른 서비스가 있으면 그 오류다.
     11. Info 로그 "The editor asset source is ready at '{Root}' (profile '{Profile}', device '{Backend}')".
   - **`Tick`**: 실행 중이면 원천 `Tick()` 한 번이다. 구독자가 있는데 `shaderTypes`가 Freeze되지 않았으면 Fatal이다(STD214 계약). 오류는 Error 로그("The editor asset source could not prepare packages ({Error})")다. 같은 오류 코드가 이어지면 처음 한 번만 남긴다. 다른 코드가 오거나 성공하면 다시 남긴다.
   - **`HasPendingWork`**: 원천 `Describe`의 `pendingRecords`가 0이 아닌지다. 셸은 이것으로 프레임 간격을 짧게 둔다(39.1절 14).
   - **`Stop`**(소멸자도 부른다): 서비스 표에서 내림 → 서비스 파괴(내준 준비자가 남았으면 서비스가 Fatal — Engine을 먼저 끝내는 것은 호출자 계약) → `RemoveListener` → 구독자 파괴 → 원천 파괴 → 너겟 캐시 `Shutdown` → scheduler `Shutdown` → 처리기 표·처리기 state → hook 등록 해제·hook 표. 실행 중이 아니면 아무것도 하지 않는다.
   - **`EditorAssetSourceProject`**(에셋 세션이 없는 호스트용): `Open(modules, projectDirectory, options)`가 타입 세션(`AssetTypeSession` — 에셋 타입 모듈 시작·등록기), 호스트 hook 표와 hook, `AssetService`(Registry 문맥 `EditorAssetSourceProjectContext{0x4544534F55524345ull, 2}` — 호스트 원천 문맥과 다름, 색인 캐시 사용)를 연다. 호스트 desc에 넣을 칸(`types`·`names`·`layout`·`index`·`configRegistry`·`configAccess`)을 접근자로 준다. 명령의 읽기 세션 여는 순서와 같다(AssetCommandlets `OpenSession`, write 거짓). DB 잠금은 쥐지 않는다(읽기만 한다 — 색인 캐시도 쓰지 않는다). 닫기는 소멸 순서다(서비스 → hook → 타입 세션).
     - `EditorAssetSourceProjectOptions`(기본값이 제품 세션): `typeModule`(비면 에셋 타입 모듈 전부 — 명령의 `typeModule`과 같다), `typeHooks`(`EditorAssetSourceHookSetup` — `registerHooks`가 null이면 `RegisterProductTypeHooks`). 시험은 fixture 타입 모듈(`AssetTestFixtures`)과 빈 hook 등록을 준다(EngineTests 프로세스에는 제품 타입 모듈 전부가 없다).
     - 실패: 빈 디렉터리·이미 열림은 `InvalidArgument`다(연 세션은 그대로다). 엔진 디렉터리를 찾지 못하면 그 오류다. 디렉터리에 `*.rocksproject`가 없으면 `NotFound`와 Error("There is no '*.rocksproject' in '{Root}'")다. 위로 올라가 찾은 다른 프로젝트도, 아무 데서도 못 찾은 것도 같다(명령 `OpenProject`와 같다). 그 밖의 찾기 오류는 그 오류다. 실패마다 Error("The editor asset source project '{Project}' could not open ({Error})")를 남기고 닫힌 상태다. 열리지 않은 세션의 접근자는 Fatal이다.
   - 스레드: 모든 함수는 호스트를 만든 스레드(Sandbox Game·셸 UI)에서 부른다.
   - AS5f: `prepareMode` 칸이 생기면 8에서 `Thread`로 둔다(STD213). 그 전에는 원천이 `Tick` 안에서 쿠킹한다.
   - 한계: 호스트 타입 세션의 TypeRegistry가 바뀌면(모듈 적재) 원천을 다시 만들어야 한다(22.4절 5 Initialize 한계). 호스트는 다시 만들지 않는다 — 다시 시작해야 한다.
3. **Sandbox 원천 모드(ES3 — STD214·STD215).**
   - 옵션: `--editor-source=<프로젝트 디렉터리>`(`--engine`과 같이 — 없으면 사용법 오류 2). `SandboxSource` 타깃의 비출시 Windows·macOS 빌드만 받는다(STD217). 그 밖(Game 타깃 `Sandbox`·Release)은 "error: --editor-source needs the SandboxSource target outside Release builds"와 종료 2다. Developer 모듈 의존(`EditorAssetSourceHost`)과 정의 `SANDBOX_EDITOR_SOURCE=1`은 `SandboxSource` 모듈 규칙에만 있다.
   - 장치 backend(39.1절 15 — 원천은 Engine 전에 backend가 정해져야 한다): `--graphics`가 backend를 고르면 그것이다. `auto`면 플랫폼 기본 backend(Windows D3D12, macOS Metal, 그 밖 Vulkan)로 정하고, 창 렌더 경로의 장치도 그 backend 하나로 만든다(auto 차례 시도를 하지 않는다 — 원천 형식과 장치 형식이 같아야 머티리얼 묶음을 쓴다). 그 장치를 만들지 못하면 지금처럼 렌더 없이 계속한다(Warning). 헤드리스 실행도 같은 backend로 원천을 만든다. 형식은 `EngineShaderFormat(backend)`, 이름은 `graphics::BackendName(backend)`다. 프로필(엔진 프로필에 프로젝트 프로필을 겹친 것)에 없는 backend는 원천 시작이 실패한다(Metal on Windows 등). OpenGL은 프로젝트 프로필의 미리보기 backend일 때만 된다(39.1절 12·39.6절 4).
   - 순서(`RunEngine` 안): 창·입력 큐·bridge 옵션 뒤, Engine Initialize 전에 `EditorAssetSourceProject::Open`(기본 옵션 — 제품 타입 모듈·제품 hook) → `EditorAssetSourceHost::Start`(desc: 프로젝트 세션 칸, Sandbox 설정 문맥, 위 backend 이름·형식, `shaders::Host().Registry()` — 아직 Freeze 전이고 Run 전에 Freeze된다, STD214). 실패면 종료 1이다(원인 Error는 프로젝트 세션·호스트가 한 번 남긴다 — STD215). 프로젝트 세션·호스트는 bridge보다 먼저 선언해 Engine·bridge 뒤, 장치·창보다 먼저 부서진다.
   - Engine 하위 시스템: 원천 모드면 `HasEngineCook`과 상관없이 EngineAssets를 넣는다(서비스가 있어 원천 모드가 된다). 쿠킹 셰이더 라이브러리 붙이기(`CookedShaderAttachment`)는 하지 않는다(엔진·머티리얼 셰이더는 개발 공급자 — MDS-3). Engine Initialize 뒤 EngineAssets가 원천 모드가 아니면(`asset.editor_source`를 끈 설정 등 — `EngineAssetsStats::editorSource` 거짓) Error("--editor-source was given but EngineAssets is not in editor source mode")와 Engine Shutdown 뒤 종료 1이다(조용히 매니페스트 모드로 돌지 않는다).
   - 같이 줄 수 없는 옵션: `--editor-source`는 엔진 실행에서만 쓰므로 엔진을 돌리지 않는 실행(`--splash-self-test`·`--showcase-self-test`·`--audio-tone`·`--microphone`·그래픽 self-test 다섯)과 `--export-sparks-dictionary`(첫 프레임 전에 끝난다)와 같이 주면 사용법 오류 2다.
   - 실행 이름: 실행 이름(충돌 보고 프로그램 이름·로그 호스트 이름·시작 단계 보정 대상 이름)은 모듈 이름(`ROCKS_MODULE_NAME` — `Sandbox`·`SandboxSource`)이다. 두 실행의 시작 보정값과 충돌 보고가 섞이지 않는다. 원천 Start 구간은 시작 화면 `HostServices` 단계 안에 든다.
   - 감싸개: `sandbox::SandboxEditorSource`가 프로젝트 세션·원천 호스트를 가진다(`Start(allocator, modules, settings, projectDirectory, backend)` — 실패 false, 원인 Error는 세션·호스트가 남긴다. `Tick`, `HasPendingWork`, 소멸이 호스트 Stop → 세션 Close). `RunEngine`이 bridge보다 먼저 선언한다.
   - 프레임: `HostLoopBridge::Options`에 감싸개 포인터(`editorSource` — 원천 모드가 아니면 null)를 둔다. bridge가 `PumpEvents` 끝(입력 `BeginFrame` 뒤)에서 `Tick`을 부른다. Engine 프레임의 하위 시스템 단계보다 앞이라 그 프레임에 끝난 준비를 같은 프레임에 거둔다.
   - 머티리얼 MDS-4a 자리: 머티리얼 세션이 ES3 뒤에 `MaterialShowcaseSupply`(bridge `EndFrame`에서 프레임마다 `HasPendingWork`를 읽는 쇼케이스 공급 판정)와 `--capture-after-supply <K>`를 더한다. 같은 bridge 포인터(`SandboxEditorSource::HasPendingWork`)를 쓴다.
   - 종료: Engine Shutdown·파괴 → 호스트 `Stop` → 프로젝트 세션 닫기. 장치보다 먼저다(구독자가 올린 snapshot은 공급자가 쥐어도 유효하다 — MDS-2 메모리 규칙).
   - 쇼케이스: `--showcase materials`의 머티리얼은 프로젝트 `Programs/Sandbox/TestContent`에서 원천이 준다. 원천 모드에서는 `asset.cooked_root`를 쓰지 않는다(EngineAssets가 무시하고 Info — 22.4.1절). `Main.cpp`의 TestContent 쿠킹 찾기(`FindTestContentCook`)와 `asset.cooked_root` 주입(`--showcase materials`·`--sky hdri`)도 원천 모드에서는 건너뛴다. 쿠킹이 없는 기계나 빈 쿠킹 루트 복사본에서도 실행이 `RunEngine`까지 가야 한다(머티리얼 MDS-4 실행 A). 쇼케이스·HDRI 하늘의 로직 경로 찾기는 `AssetManager::FindByPath`다(원천 모드면 준비자 색인이 권위 — 로더 `FindByPath`는 매니페스트만 본다). 찾지 못한 Error 문구는 "was not found ({Error}); ... cook Programs/Sandbox/TestContent or run SandboxSource --editor-source"다.
   - 확인: `SandboxSource --editor-source=Programs/Sandbox/TestContent --engine --showcase materials --frames N`(Windows Debug 출력 `out/dotnet-windows-sandboxsource-debug/bin/SandboxSource.exe`)이 시작 로그(원천 ready·EngineAssets 원천 모드)를 남기고 0으로 끝난다. 쿠킹 루트는 `Programs/Sandbox/TestContent/Saved/EditorCooked/Windows`다. 캡처 확인은 MDS-4(머티리얼 세션)가 한다.
4. **Strata 셸(ES4 — STD215·STD216·STD218).** ES4a(셸 원천)와 ES4b(Tryout 설정 문맥·EngineAssets)로 나눈다.
   - `ShellAssets::Names()`를 더한다. DB 잠금은 호스트가 잡으므로 `EditorAssetSession`에 잠금 접근자를 더하지 않는다.
   - 셸 재료 `ShellAssetSource`(EditorFramework private `Shell/ShellAssetSource.h/.cpp`)가 호스트를 쥔다. RunWindows에서 `assets.Open` 바로 뒤, `ShellLevels`보다 먼저 만든다. `Start`는 셸 알림 서비스가 주 창 목록에 붙은 뒤(루프 전)에 부른다 — 그 전에는 알림 서비스가 실패 알림을 버린다(NotReady). Tryout Play는 루프 안에서만 일어나므로 원천이 먼저 선다. 그래서 편집 World·viewport 연결(ST9b4)과 Tryout Engine이 모두 먼저 부서지고 원천이 뒤에 부서진다. `ShellAssets`는 그보다 뒤다.
   - 시작: 프로젝트가 없거나 `args.settings`가 null이면 Info("The editor asset source is off: {Reason}") 뒤 끝(STD216). 있으면 desc = 셸 에셋 세션(`Layout`·`Service().Index()`·`Packages()` Registry·access)·`ShellAssets::Types()`·`Names()`·`args.settings`·`args.graphicsBackend` 이름과 형식·`shaderTypes` null(ST9b4가 STD214대로 옮긴다)이다. 실패하면 알림("The editor asset source could not start. Tryout runs without assets.", Loc `Shell.AssetSource.StartFailed` — 오류 이름은 부가 글, Show Log 링크, Tryout 시작 실패 알림과 같은 꼴)이고 셸은 계속 뜬다. 생성 인자는 셸 에셋 재료의 세션·`Types()`·`Names()`다(시험이 `ShellAssets` 없이 세션 시험 장면으로 만든다).
   - 프레임: frame update의 `ShellTryout::Tick` 바로 앞에서 호스트 `Tick`을 부른다(Engine 프레임 밖, `ShellAssets::Tick` 뒤 — live resize의 `RenderNow`에서는 쿠킹하지 않는다). background update 반환값에 `HasPendingWork()`를 더한다(쿠킹 사이에 1초씩 자지 않게).
   - Tryout 설정 문맥(ES4b — STD218, 35.13절 7을 고친다):
     1. HostConfig: `HostSettingsOptions::processDefault`(기본 참). 거짓이면 Initialize가 `MakeProcessDefault` 단계를 건너뛴다(묶음 없는 스레드의 CVar 쓰기는 계속 셸 문맥으로 간다). ConfigSystem 5.4절에 같이 적는다(ConfigSystem 개정 18).
     2. 만들기: `EditorShellArgs::bootTryoutSettings`(`bool (*)(HostSettings&, void* state) noexcept`와 `bootTryoutState`)다. RocksStrata는 셸 부트와 같은 입력(엔진·프로젝트·플랫폼·사용자 층, 같은 명령줄 `--set`)에 `processDefault = false`, hot reload 없음으로 `BootStrataSettings`를 부른다(입력 칸 `processDefault`·`hotReload`). 칸이 null이면(시험 셸) Tryout은 지금처럼 설정 문맥 없이 돈다(시작마다 Info "Tryout runs without its own settings context"). boot는 셸 문맥 snapshot 명시 묶음 안에서 부른다 — `CompleteStartup`의 게시가 묶음 없는 셸 스레드를 Tryout 문맥에 다시 묶지 않게 한다(39.1절 17).
     3. 수명: `ShellTryout`이 시작마다 `HostSettings`를 만들어 세션·`GameStartConfig`와 같이 쥐고, 세션을 놓는 자리마다 세션을 부순 뒤 놓는다(Engine이 빌린다). boot가 실패하면 세션을 시작하지 않고 시작 실패 알림(`NotifyStartFailed(DependencyFailed)` — 엔진 묶음 시작 실패와 같은 코드)이다(원인 Error는 `HostSettings`가 남긴다).
     4. 묶음: Tryout Engine 호출(`Initialize`·`RunFrame`·`Shutdown`, 세션 `Start`·`Tick`·`Stop`을 거침)마다 `ShellTryout`이 세 걸음으로 부른다: Tryout 문맥의 지금 snapshot으로 바깥 `cvar::SnapshotBinding` → 그 안에서 `Sync`(명시 묶음이 있어 셸 스레드 묶음을 바꾸지 않는다) → 새 snapshot(`Acquire`)으로 안쪽 묶음 → Engine 호출. 묶음 없이 먼저 `Sync`하면 셸 스레드가 Tryout 문맥에 묶이고 범위가 끝나도 셸 문맥으로 돌아오지 않는다. 범위 안 Engine의 Sync도 스레드 묶음을 바꾸지 않고, 두 범위가 끝나면 셸 묶음으로 돌아온다(39.1절 17 — LIFO). Sync 실패는 Error 한 번(이어지는 동안 다시 남기지 않음) 뒤 앞 값으로 계속한다(Engine 프레임 Sync와 같은 규칙).
     5. 쓰임: Tryout 시작 인자 `settings`와 `BuildGameStartConfig`의 `settings`가 Tryout 문맥이다(`BuildGameStartConfig`도 Tryout 묶음 안에서 부른다). 셸 설정 화면·콘솔의 변경은 셸 문맥만 바꾼다 — Tryout은 다음 Play부터 본다(39.6절 7).
   - Tryout EngineAssets(ES4b — 39.1절 9를 고친다): Tryout 설정 문맥이 있고 원천이 실행 중이면 Tryout 시작 인자 `subsystems`에 `EngineAssetsSubsystemType()`을 넣는다(`ShellTryout`은 `ShellAssetSource`를 빌려 `IsRunning`을 본다 — 원천이 먼저 만들어지고 나중에 부서진다). 원천이 없으면 넣지 않는다(쿠킹 루트가 없는 개발 트리에서 Tryout 시작이 실패하지 않게). `TryoutSession`의 Warning("has no editor asset source")은 세션 Engine에 EngineAssets가 없거나 원천 모드가 아닐 때만 남긴다.
   - self-check(self-test 프로젝트): 원천 실행 중, 서비스 표에 `AssetPrepareService`가 있음. Tryout self-test가 Tryout Engine의 `EngineAssetsStats::editorSource`가 참인지 본다.
   - 37장 STD193 문구("no editor asset source")는 원천 시작이 실패한 경우만 남는다(ST9b4 때 맞춘다). 35.5절 7·35.13절 7은 이 단계에서 고친다.

### 39.4 시험

- **ES1:** 명령 실행 파일 빌드와 쿠킹 명령 시험(`Rocks.Commandlet.Tests`의 `asset-cook`)이 회귀한다. 전역 binding을 다른 binding이 쥐고 있으면 Busy인 것도 그대로다.
- **ES2(EngineTests — 원천 시험 장면, fixture 등록 칸):**
  - 공통: 시험은 메모리 파일 시스템에 `Engine/Config/TargetProfiles/Windows.json5`(backend Vulkan 하나)와 `Engine/Config/EngineContent.json5`를 쓰고 `engineConfigDirectory = "<root>/Engine/Config"`(배치 루트 아래 절대 경로)로 준다. 원천 시험 장면이 쥔 DB 잠금은 놓는다(호스트가 잡는다). 설정 읽기 단계를 실제로 지난다. 쿠커 모듈은 `test::ProcessModules()`로 싣는다(이미 실렸으면 그대로다).
  - `EditorAssetSourceHost_StartStop`: Start 뒤 원천 Initialize·서비스 표에 `AssetPrepareService`·구독자 없음(Info 로그). 서비스로 만든 준비자로 에셋 하나를 Begin → `HasPendingWork` 참 → `Tick` → Ready. 준비자를 놓은 뒤 Stop → 서비스 표에서 빠짐·원천 없음. 다시 Start 가능.
  - `EditorAssetSourceHost_StartFailures`: 필수 칸 null·두 번째 Start `InvalidArgument`, 잘못된 프로필 파일 → 설정 단계 실패·서비스 없음·잡은 것 놓음(다시 Start 성공), 장치 backend가 프로필에 없음 → 원천 단계 실패, 다른 잠금 객체가 DB 잠금을 쥠 → 원천 단계 Busy, 이미 등록된 `AssetPrepareService` → 서비스 단계 실패·원천 놓음. 성공한 Start 뒤 DB 잠금이 풀려 있다(다른 객체가 잡을 수 있다).
  - `EditorAssetSourceHost_SourceOnlyTables`: 등록 함수가 원천 전용 표로 불림(셸 표와 다른 객체). 셰이더 타입 등록부를 준 Start는 구독자를 붙이고 desc에 원천 전용 머티리얼 처리기의 `bundles`·`rebuilder`가 들어감(`Stats().listeners` 1, `materialParts` 호출). fixture 재료의 `rebuilder`는 null이라 재료 전달 자체와 제품 기본 등록(`registerHooks`·`registerProcessors` null — `ProductCookProcessors` 소유·재료)은 ES3 Sandbox 실행이 덮는다.
  - `EditorAssetSourceHost_TickLogsOnce`: 고장 상태 원천의 `Tick` 오류가 연속이면 Error 한 번. 고장은 `sourceAllocator`의 실패 주입(n번째 할당부터 실패)으로 만들고, 첫 Tick 오류가 난 n에서 원천 고장 로그("the source is broken")가 있고, Tick을 더 불러도 Error는 한 번이며 원천 `Tick`은 계속 같은 오류다. 원천 `Tick` 오류는 고장 상태에서만 나서(일시 실패 없음) "성공·다른 코드 뒤 다시 남김"은 공개 API로 만들 수 없다 — 그 분기는 코드 검토로 확인한다.
  - `EditorAssetSourceProject_OpenClose`: 프로젝트 세션 칸이 채워짐(배치 루트·Game 마운트·엔진 디렉터리·색인 — `/Engine` 마운트도 색인하므로 비지 않음·설정 Registry 문맥), 연 동안 다른 객체가 DB 잠금을 잡을 수 있음, 두 번째 Open `InvalidArgument`·연 세션 그대로, 닫은 뒤 다시 열림.
  - `EditorAssetSourceProject_OpenFailures`: 빈 디렉터리 `InvalidArgument`, 기술자 없는 디렉터리 `NotFound`와 기술자 없음 Error, 없는 디렉터리 실패, 실패마다 Error("could not open")와 닫힌 상태.
  - `EditorAssetSourceProject_Contexts`: 문맥 상수 셋(`EditorAssetSourceContext`·`EditorAssetSourceProjectContext`·`CommandletAssetContext`)이 서로 다름. 셸 `EditorAssetContext`와의 비교는 ES4 EditorTests가 한다(EngineTests는 Editor 층 모듈을 보지 않는다).
- **ES3(Sandbox 실행):** 39.3절 3 확인 실행. 원천 시작 실패(없는 프로젝트) → 종료 1과 Error. `--editor-source`에 `--engine`이 없으면 종료 2. `--graphics=metal`(Windows) → 원천 단계 실패·종료 1. `--graphics=opengl` → TestContent 미리보기 backend로 시작·종료 0. Game 타깃 `Sandbox`의 `--editor-source` → 종료 2. Game 타깃 `Sandbox` 빌드가 회귀하지 않음.
- **ES4a(EditorTests·self-check):** 위 self-check(`CheckAssetSource`), `ShellAssetSource_Contexts`(원천 문맥 상수 둘이 셸 `EditorAssetContext`와 다름), `ShellAssetSource_OffWithoutProject`·`ShellAssetSource_OffWithoutSettings`(Info 한 번, Error 없음, 원천 없음, 서비스 표 그대로), `ShellAssetSource_StartFailureNotifies`(엔진 설정 없는 시험 엔진 폴더 → 호스트 Error, 실패 알림 시도 — 셸 밖이라 알림 서비스의 버림 Warning 한 번, 원천 없음, 서비스 표 그대로).
- **ES4b:** `HostSettings_SecondContext`(HostConfig 시험 — `processDefault = false` 둘째 문맥이 Initialize·CompleteStartup 되고 프로세스 기본은 첫 문맥, 기본 참 둘째는 `AlreadyExists`), Tryout self-test가 Tryout Engine의 `EngineAssetsStats::editorSource` 참·Tryout World 설정 문맥이 셸 문맥과 다른 객체, Tryout 프레임 뒤 셸 스레드 CVar 읽기가 셸 값(셸에만 바꾼 값으로 대조), boot 칸 null이면 Info와 지금 동작.

### 39.5 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ES1 | `ProductCookProcessors` 모듈로 옮김, 명령 쪽 전역 binding 감싸개(STD212·세부 1) | 빌드, 쿠킹 명령 시험 — 끝(5fdc75781, 리뷰 반영: 한 state 한 번 등록·문서 위치) |
| ES2 | `EditorAssetSourceHost`·`EditorAssetSourceProject`(STD211·STD213·STD214·세부 2) | EngineTests — 끝(787cba9bc, 리뷰 반영 e8c3bc9c0) |
| ES3 | Sandbox 원천 모드(세부 3 — 타깃 `SandboxSource`, STD217). push 뒤 머티리얼 세션(MDS-4)에 알림 | Sandbox 확인 실행 — 끝(d70386812, 리뷰 반영: 원천 모드 채택 확인·옵션 조합·실행 이름) |
| ES4a | Strata 셸 `ShellAssetSource`(세부 4 — `ShellAssets::Names`, 시작·알림, frame update Tick, background update 대기) | EditorTests, self-check |
| ES4b | Tryout 설정 문맥(STD218 — `HostSettingsOptions::processDefault`, `bootTryoutSettings`, 명시 묶음)·Tryout EngineAssets | ConfigTests(processDefault), EditorTests, Tryout self-test |

순서: ES1 → ES2 → ES3 → ES4a → ES4b. 머티리얼 세션의 MDS-4가 Sandbox 원천 모드를 기다리므로 Sandbox를 Strata 셸보다 먼저 한다. 단계마다 리뷰어 하나.

### 39.6 UE와 다른 점·한계

1. **에디터도 쿠킹 결과를 읽는다.** UE 에디터는 쿠킹하지 않은 패키지를 읽고 파생 데이터만 따로 빌드한다. Rocks는 에디터 안에서도 원천이 쿠킹한 결과를 Engine이 읽는다(22장 EPS1). 그래서 원천 호스트라는 UE에 없는 층이 생긴다.
2. **원천 시작 실패에도 편집기는 뜬다.** UE에는 대응하는 실패가 없다. Rocks는 알림 뒤 Tryout이 에셋 없이 돈다(STD215).
3. **처리기 설정 층.** 원천 처리기는 호스트 설정 문맥을 그대로 읽는다(Strata는 사용자 층 포함). `asset-cook`은 엔진·프로젝트 층만이다. 사용자 층이 물리·navigation 쿠킹 값을 바꾸면 원천 결과가 `asset-cook`과 다를 수 있다. 원천 루트(`EditorCooked`)는 게임 쿠킹 루트와 따로라 섞이지 않는다.
4. **OpenGL 장치.** 엔진 Windows 프로필에는 OpenGL이 없어 프로젝트 프로필이 미리보기 backend로 두지 않으면 `--graphics=opengl` 실행은 원천을 만들지 못한다(Error·알림). TestContent는 둔다(RS8c2). 미리보기 backend를 바꾸면 원천 쿠킹 기록이 다른 프로필로 보고 처음부터 다시 쿠킹한다("was made with another profile or settings; starting over").
5. **원천 모드는 따로 빌드한 실행 파일이다.** UE는 에디터 실행 파일 하나가 `-game`으로 같은 일을 한다. Rocks는 Sandbox 소스를 에디터 데이터 Program 타깃(`SandboxSource`)으로 한 번 더 컴파일한다(STD217). 모듈 규칙이 타깃 종류를 보게 되면 다시 본다.
6. **원천 모드의 F1 텍스처 목록은 비어 있다.** Sandbox 상태 패널의 쿠킹 텍스처 목록(`CookedTextureLibrary`)은 쿠킹 매니페스트 항목에서 만들고, 원천 모드 매니페스트에는 항목이 없다("Requested 0 cooked textures"). 장면 렌더는 렌더 장면 캐시가 원천에서 받은 에셋을 쓰므로 영향이 없다. 목록을 원천 색인에서 만드는 일은 Sandbox 상태 패널 후속이다.
7. **Tryout 설정은 Play 때 고정된다.** UE PIE는 에디터 설정·CVar를 같이 써서 Play 중 콘솔 변경이 PIE에 바로 닿는다. Rocks Tryout은 Play마다 따로 세운 문맥을 쓰므로 Play 중 셸 설정 화면·콘솔 변경은 다음 Play부터다(STD218). Tryout 문맥을 고치는 콘솔은 ST10d(세션 여럿) 때 본다.

### 39.7 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-15 | 설계: 원천 호스트 모듈·처리기 묶음 옮김·원천 전용 표·구독자 조건·시작 실패·프로젝트 조건(STD211–STD216), 단계 ES1–ES4 |
| 2 | 2026-12-15 | 설계 리뷰 반영: Tryout Engine에 EngineAssets가 없음(39.1절 9 — ES4가 Tryout 시작 인자·Warning 조건을 고침), 쿠커 모듈 싣기와 호스트 프로필 읽기 감싸기, 설정 문맥 null은 건너뜀, 셸 자리는 `ShellLevels` 전, `Tick`은 frame update·`HasPendingWork`, 구독자는 `Start` 때만(STD214), hook·처리기 등록 칸(STD213), 호스트 소유물, 장치 형식은 호출자가, `EditorAssetSourceProject`, Sandbox 단계를 ES3로 앞당김, 한계 3·4 |
| 3 | 2026-12-15 | ES1 결과(39.1절 4). ES2 세부: 등록 칸 struct(`EditorAssetSourceHookSetup`·`EditorAssetSourceProcessorSetup`)·머티리얼 재료 함수(`materialParts`)·`engineConfigDirectory`·단계 이름·worker 시작 실패 Warning, 시험 설정 파일. ES3 세부: bridge 포인터와 `PumpEvents` Tick 자리, MDS-4a 자리, 쇼케이스 쿠킹 찾기 건너뛰기(머티리얼 세션 요청) |
| 4 | 2026-12-15 | DB 잠금: 셸 세션은 쓰기 범위 밖에서 잠금을 쥐지 않으므로(39.1절 13) desc의 `lock`을 빼고 호스트가 원천 `Initialize` 동안만 잡는다. `EditorAssetSourceProject`는 잠금을 쥐지 않고, ES4의 `EditorAssetSession` 잠금 접근자는 더하지 않는다. 시험 맞춤 |
| 5 | 2026-12-15 | ES2 구현 맞춤: desc `sourceAllocator`(시험 실패 주입), `EditorAssetSourceProjectOptions`(`typeModule`·`typeHooks` — 기본값 제품 세션), `Open` 실패와 로그, 설정 거부·Tick 오류·이미 실행 중 로그 문구, 시험의 엔진 설정 경로는 배치 루트 아래 절대 경로, 프로젝트 시험을 셋으로 나눔(`OpenClose`·`OpenFailures`·`Contexts`), 셸 `EditorAssetContext` 비교는 ES4로 |
| 6 | 2026-12-15 | ES3 세부: Sandbox `RunEngine` 순서 확인(39.1절 15 — Freeze·장치는 Engine 뒤). 호스트 `Start`는 Engine Initialize 전(등록부는 첫 `Tick` 전 Freeze — STD214 문구, 호스트 `Tick` Fatal 계약). `auto` 장치 backend는 플랫폼 기본(Windows D3D12)으로 정하고 장치도 그 backend로 만듦. Release·`--engine` 없음 종료 2, 선언 순서 |
| 7 | 2026-12-15 | ES2 리뷰 반영: 장치 backend 진단은 미리보기 backend도 봄, 프로젝트 기술자를 못 찾은 것도 기술자 없음 Error·`NotFound`, 설정 거부 로그에 item, 너겟 `Open` 실패 경로 로그, 원천이 DB 잠금 포인터를 저장하지 않음(AssetSystem 22.4절), 시험 보강(고장 상태 확인·서비스 단계 `AlreadyRegistered`·기술자 없음 로그), 재료 전달·제품 기본 등록은 ES3 실행이 덮음 |
| 8 | 2026-12-15 | ES3 타깃: Game 타깃 Sandbox는 에디터 데이터가 없어 쿠킹 모듈을 컴파일하지 못함(39.1절 16). 원천 모드는 Program 타깃 `SandboxSource`·모듈 규칙 `SandboxSource`(같은 소스, STD217), 그 밖 실행은 종료 2와 새 문구, 확인 실행 경로, 시험·한계 5 |
| 9 | 2026-12-15 | ES3 확인 결과: OpenGL은 프로젝트 프로필 미리보기 backend면 됨(39.1절 12 — TestContent RS8c2), 실패 확인은 `--graphics=metal`, 쇼케이스·HDRI 하늘 경로 찾기는 `AssetManager::FindByPath`(원천 색인)·Error 문구, ES2 끝 표시, 한계 4 |
| 10 | 2026-12-15 | ES3 구현 맞춤: 감싸개 `SandboxEditorSource`(세션·호스트 소유, `Tick`·`HasPendingWork`), 원천 호스트 헤더를 include하는 구현은 `EditorSource` 폴더에 두고 `SandboxSource` 규칙만 컴파일(Game 모듈 include 검사), bridge 포인터 형 |
| 11 | 2026-12-15 | ES3 리뷰 반영: Engine Initialize 뒤 EngineAssets 원천 모드 확인(아니면 종료 1), 같이 줄 수 없는 옵션, 실행 이름은 모듈 이름, 한계 6(F1 텍스처 목록), ES3 끝 표시 |
| 12 | 2026-12-15 | ES4 세부: ES4a·ES4b로 나눔, 39.1절 17(셸 설정 문맥·스레드 묶음), STD218 Tryout 설정 문맥(둘째 `HostSettings`·`processDefault`·`bootTryoutSettings`·명시 묶음), Tryout EngineAssets 조건과 Warning 조건, 시험, 한계 7 |
| 13 | 2026-12-15 | ES4a 구현 맞춤: 실패 알림의 오류는 부가 글, `ShellAssetSource` 생성 인자(세션·타입·이름), 시험 이름 |
| 14 | 2026-12-15 | ES4a 리뷰 반영: `Start`는 알림 서비스가 붙은 뒤(실패 알림이 버려지지 않게), 실패 경로 시험 |
| 15 | 2026-12-15 | ES4b 묶음 순서 정정(바깥 묶음 → Sync → 안쪽 묶음 — 묶음 없는 Sync는 셸 스레드를 Tryout 문맥에 묶는다), boot도 셸 snapshot 묶음 안, boot 실패 알림 `DependencyFailed`, `BuildGameStartConfig`도 Tryout 묶음 안, `ShellTryout`이 `ShellAssetSource`를 빌림, ConfigSystem 절 번호 5.4 |
