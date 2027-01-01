# 파이프라인 미리 준비 설계 — 7. 준비 전 정책(PPW5)

[목차](README.ko.md)

## 7. 준비 전 정책(PPW5)

### 7.1 section 단위로 정한다(PPD5)

그리기 하나씩 건너뛰면 안 된다. depth prepass는 그렸는데 base pass를 건너뛰면 뒤 물체가 가려진 검은 구멍이 남고, 그림자만 남는 물체도 생긴다.

이미 section 단위 판정이 있다. 텍스처가 아직 없으면 `SectionMaterialChoice::Wait`이고 그 section은 모든 pass에서 빠진다. 파이프라인도 같은 자리에 넣는다. `RenderMaterialReason::PipelinesPending`을 더하고, section이 쓸 **필수** 파이프라인이 모두 끝날 때까지 다음 가운데 하나를 한다. 필수는 6.3절의 `Low`가 아닌 것이다.

| `render.pipeline_prewarm.unready` | 하는 일 |
|---|---|
| `Wait`(기본) | 그 section을 그리지 않는다. UE 기본과 같다 |
| `EngineDefault` | 엔진 기본 머티리얼로 그린다. 그것도 준비 전이면 `Wait`이다 |
| `Block` | 지금처럼 기다려서 만든다 |

**이 정책은 처음 나타나는 물체에만 쓴다.** 한 번 그려진 section은 `PipelinesPending`으로 돌아가지 않는다. 그 경우는 7.2절이다.

**판정하는 자리.** 머티리얼 적용과 후보 만들기 뒤, view 묶음을 만들기 앞이다. 둘 다 `ApplyFrame` 안에 있고, 파이프라인 캐시는 그 뒤의 `AddScenePasses`에만 전달된다(`RendererLaneScenes.cpp`). `RendererMaterialContext::bundleProvision`처럼 `RendererGpu`가 답하는 함수 하나를 문맥에 더해 캐시에 닿게 한다. 그래서 이번 프레임의 view 설정 목록도 `ApplyFrame` 앞에서 정한다.

**새 설정을 만드는 물체.** GBuffer D를 쓰는 첫 물체처럼 6.2절 3번의 새 조합을 장면에 들여오는 행은, 자기 파이프라인만이 아니라 **다른 행들이 그 조합으로 그릴 파이프라인까지** 끝나야 나타난다. 기다리는 행은 묶음에 없으므로 그동안 화면은 옛 조합으로 그려진다. 먼저 나타나면 다른 물체가 모두 `Missed`나 `Late`가 된다.

**Polyte.** 지금은 section 하나가 빠지면 인스턴스 전체를 Polyte로 그리지 못한다. 그대로 두면 하나가 기다리는 동안 다른 section이 보통 메시 경로로 그려지고, 그 경로의 파이프라인까지 필요해진다. Polyte로 그릴 수 있는 인스턴스는 하나라도 기다리면 전체가 기다린다.

기다리는 이유가 파이프라인이면 지금의 section마다 남기는 Info 로그를 쓰지 않는다. 프레임마다 수만 모아 통계에 넣는다.

기다리던 행만 다시 판정한다. `Collect`의 변화 번호가 그대로면 그것도 하지 않는다. 번호가 지워졌으면(`Missing`) 다시 요청한다. 요청 자체가 실패했거나, 다시 요청한 것도 지워졌으면 그 section은 `Block`으로 본다. 기다림이 끝나지 않는 일은 없어야 하고, 그릴 때 만들면 까닭이 오류로 드러난다.

**실패.** 필수 파이프라인이 하나라도 실패하면 그 section 전체를 엔진 기본 머티리얼로 바꾸고 Error를 한 번 남긴다. 실패한 그리기만 빼면 깊이만 남는 검은 구멍이 생긴다. 기본 머티리얼의 파이프라인도 실패하면 section을 모든 pass에서 뺀다. 어느 쪽이든 기다림은 끝난다. 반투명처럼 기본 머티리얼로 바꿀 수 없는 section은 지금의 대체 규칙을 따른다.

엔진 기본 머티리얼의 파이프라인은 장면을 열 때 가장 먼저 `Required`로 요청하고, 새 정점 입력이 처음 나타나면 그 조합도 함께 요청한다.

### 7.2 이미 보이는 물체는 사라지지 않는다(PPD6)

| 바뀐 것 | 하는 일 |
|---|---|
| 메시·LOD·머티리얼 배정 | 아래 "인스턴스 교체" |
| 같은 머티리얼 id의 내용(에디터 편집) | 새 파이프라인이 끝날 때까지 엔진 기본 머티리얼로 그린다. 셰이더 컴파일 중(`Compiling`)과 이어지는 같은 모습이다. 옛 항목으로 새 머티리얼을 그리지 않는다 |
| 셰이더 집합 | 코드가 같은 것은 그대로 적중한다. 엔진 셰이더처럼 코드가 바뀐 것은 모두 `Required`로 넣고 그 프레임에서 기다린다. 개발 중에만 있는 일이다 |
| 그래픽스 옵션, 볼륨 라이트맵 켜짐, 화면에 바로 나오는 새 view(분할 화면) | 새 설정의 파이프라인을 모두 `Required`로 넣고 그 프레임에서 기다린다. 멈춤은 한 번이고 여러 스레드가 나누어 만든다(PPO1) |
| capture·썸네일 view | 그 view의 설정이 모두 끝날 때까지 **찍기를 미룬다**. 다른 화면의 물체는 건드리지 않는다. 썸네일은 `EditorFramework/Private/Thumbnails`의 준비 단계에 조건을 더한다 |

**인스턴스 교체.** 게임은 새 id를 더하고 옛 id를 같은 packet에서 뺀다(`RenderSceneSubsystem.cpp` `RestartPrimitive`). 렌더러는 두 id의 관계를 모르므로 새 행이 기다리면 물체가 사라진다.
1. `RenderInstanceAdd`에 `replaces`(대신하는 옛 id)를 더한다.
2. 렌더러는 새 행이 준비될 때까지 옛 행을 그리고 새 행을 모든 pass에서 뺀다. 준비된 프레임에 둘을 바꾼다. 두 행을 함께 그리거나 둘 다 빼는 프레임은 없다.
3. 렌더러가 바꾼 id를 게임에 알린다. 게임은 그때 옛 id를 뺀다. 행 번호가 id의 slot 번호이므로 렌더러가 제거를 혼자 미루면 재사용된 slot과 부딪힌다.
4. 기다리는 동안 게임은 변환과 pose를 두 id에 모두 보낸다.

LOD만 바뀌면 정점 입력과 머티리얼이 대개 같아 같은 프레임에 준비가 끝난다. 이 경우 지금과 순서가 같아야 한다.

### 7.3 캐시된 그림을 갱신한다

물체가 늦게 나타나면 그 물체 없이 만들어 둔 결과가 남는다. 행의 판정이 `PipelinesPending`에서 풀리면 `MaterialRevision`과 `ShapeFrame`을 올린다. 정적 그림자 캐시의 서명이 이 둘을 본다(`ShadowCasterLists.cpp`). VoxelConeTracing의 행 추적, path tracing 누적, GPU Scene·광선 장면도 같은 신호로 갱신되는지 단계마다 시험한다.

반사·하늘 캡처의 시작 판정은 이미 `WaitingSections()`가 0이기를 기다리고(`Renderer.cpp`), Radia 카드는 `HasWaitingSections`인 행을 미룬다(`RadiaScene.cpp`). 새 이유도 이 수에 들어가야 한다. `captureDrawsPending`은 메시 버퍼와 지형이 덜 준비된 때만 켜지므로 이 일을 하지 못한다.

물체가 계속 들어오는 장면은 기다리는 수가 0이 되지 않아 capture를 끝내 못 찍을 수 있다. 파이프라인 대기는 **찍으려 한 때 있던 행만** 기다리고, 그 뒤에 들어온 행은 세지 않는다. 여섯 면을 나누어 찍는 동안 그 행이 다시 기다리게 되면 처음부터 다시 찍는다.

### 7.4 다시 그리기와 진행 상황

Realtime이 꺼진 에디터 viewport는 바뀐 것이 있을 때만 그린다. 파이프라인이 끝난 것도 다시 그릴 이유다.
- `CollectViewsToRedraw`가 `PipelinesPending` section이나 6.4절에서 미룬 것이 있는 장면의 view를 넣는다. 풀린 프레임에 한 번 더 그린다.
- `ShellSceneConnection::HasPendingWork`가 남은 `Required` 요청을 일로 센다.

`SceneLaneRenderer::PipelineProgress()`가 기다리는 section 수와 남은 `Required` 요청 수를 돌려준다. 아무 스레드에서나 부른다. 로딩 화면과 월드 스트리밍은 이 값이 0이 될 때까지 화면 전환을 미룰 수 있다. 상한 시간은 쓰는 쪽이 정한다. 엔진이 스스로 게임을 멈추지 않는다.
