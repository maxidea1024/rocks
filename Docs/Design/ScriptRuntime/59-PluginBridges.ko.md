# 59. 플러그인이 등록하는 bridge

플러그인 모듈이 Sparks에 host 정의 함수를 넣는 자리다. 첫 소비자는 [ScreenCanvas](../ScreenCanvas.ko.md)의 SC6b다: `RenderTarget`과 `DynamicMaterial`을 받아 화면에 그리는 함수.

## 59.1 문제

리플렉션 함수로 드러낼 수 없는 것이 있다. 유지 자원(`RenderTarget`, `DynamicMaterial`)은 엔진 타입이 아니라 host 값이라 리플렉션 함수의 인자나 결과가 될 수 없다. 이런 함수는 bridge가 `ScriptRuntime::DefineHostFunction`으로 정의한다. 그런데 bridge를 session에 넣는 곳은 `ScriptProgramHost::InstallBridges`뿐이고, 거기에는 엔진 bridge 여덟이 적혀 있다. 엔진은 플러그인에 의존할 수 없으므로 플러그인 bridge를 넣을 길이 없었다.

UE에서는 플러그인 모듈의 `UFUNCTION`이 그대로 Blueprint에 드러나고 `UTextureRenderTarget2D*`도 보통 객체라 이 문제가 없다.

## 59.2 결정

- **pb-D1 목록.** `ScriptBridgeCatalog`(ScriptGame)를 둔다. ScriptGame 모듈이 시작할 때 만들어 호스트 서비스로 올린다. 플러그인 모듈은 `ScriptBridgeOffer`로 자기 만들기 함수를 올리고 내린다. World Subsystem을 올리는 방식(EngineRuntime 40장 ERD135)과 같다.
- **pb-D2 session마다 하나.** 목록에는 객체가 아니라 만드는 함수를 둔다. 게임, 편집 World, 임시 Registry, 쿠킹의 session이 한꺼번에 열릴 수 있고, bridge 하나는 session 하나만 섬긴다. host가 만들어 갖고, session보다 늦게, 엔진 bridge보다 먼저 없앤다.
- **pb-D3 차례.** 엔진 bridge 뒤에 올린 차례(모듈 시작 차례)로 넣는다. 만드는 함수는 같은 session의 에셋, 입력, 렌더링 bridge를 받는다.
- **pb-D4 실패.** 만들지 못하거나, null을 주거나, 확장 이름이 겹치면 host를 열지 못한다. Error에 모듈 이름을 적는다. 빠뜨린 채 열면 그 함수를 쓰는 모듈이 나중에 까닭 모르게 거부된다.
- **pb-D5 네 곳에 잇는다.** 프로그램을 여는 곳은 넷이고 모두 `ScriptProgramBridges::catalog`를 준다: 게임(`ScriptGameSubsystem`), 레벨 편집기 셸(`ShellSparksEditScripts`, 셸 명령 포함), 쿠킹(`asset-cook`), 편집기 에셋 소스(`EditorSourceScripts`). 쿠킹도 프로그램을 링크하므로 빠지면 쿠킹에서 거부된다. 합류 host는 parent의 설정을 쓴다.
- **pb-D6 인자 읽기.** `ScriptRenderingBridge::TargetOf(value)`와 `MaterialOf(value)`가 host 값을 `RenderTargetRef`와 `RuntimeMaterialId`로 바꾼다. 없는 값과 놓은 값은 IsNull이고, 다른 종류의 값은 `TypeMismatch`다. 사용자를 더하지 않으므로 부름 뒤에도 쓰려면 부른 쪽이 쥔다.
- **pb-D7 상한.** session 확장의 상한을 16에서 32로 올린다. 엔진이 여덟을 쓴다.
- **pb-D8 내리기.** 목록으로 연 host가 모두 없어진 뒤에 모듈을 내린다. 엔진 묶음의 모듈은 엔진 Subsystem과 셸이 끝난 뒤에 내려가므로 지켜진다. 실행 중에 플러그인을 내리는 기능이 생기면 그때 host를 먼저 닫게 한다.

## 59.3 플러그인이 할 일

1. 모듈의 `Build.cs`에 `ScriptGame`, `ScriptRuntime`, `ScriptWorld`, `SparksVm`을 더한다. render target과 머티리얼을 받으면 `ScriptRendering`도 더한다.
2. `<모듈>.sparkbind.json5`를 `Build.cs` 옆에 두고 함수를 선언한다([53장](53-EI12.ko.md) a-D1). 리플렉션 타입에 더하면 `extends`다.
3. `ScriptSessionBridge`를 상속해 `Extension()`을 준다. install에서 `DefineHostFunction`으로 같은 ID의 함수를 정의한다. `ScriptTerrainBridge`가 본보기다.
4. 모듈 `Startup`에서 `ScriptBridgeOffer::Offer`를 부르고 `Shutdown`에서 `Withdraw`를 부른다.

Sparks 선언은 그 플러그인이 타깃에 들 때만 생긴다. 서버 타깃에서 플러그인을 빼면 그 함수를 쓰는 스크립트는 컴파일되지 않는다.

## 59.4 시험

- `ScriptBridgeCatalog_*`(ScriptGame): 올리기와 내리기의 규칙, host의 차례와 수명, 합류 host의 새 bridge, 세 가지 실패, 스크립트가 플러그인 함수를 부르는 끝단과 목록이 없을 때의 링크 거부.
- `ScriptRendering_HoldsUsers`: `TargetOf`와 `MaterialOf`의 값, 없음, 놓은 값, 다른 종류.
- `ScriptWorld_ExtensionRegistrationRules`: 새 상한.
