# 파이프라인 미리 준비 설계 — 4. 측정(PPW1)

[목차](README.ko.md)

## 4. 측정(PPW1)

먼저 잰다. 뒤 단계의 효과는 이 숫자로만 판정한다.

만들기마다 다음을 남긴다.
- 원인: `Missed`(요청한 적이 없어 lane이 만듦), `Late`(요청했지만 lane이 필요할 때까지 끝나지 않음), `Prewarm`(미리 만듦). `Missed`는 모으기의 빈틈이고 `Late`는 시간이 모자란 것이다. 고칠 곳이 달라 나누어 센다. PPW3 전에는 모두 `Missed`다.
- 드라이버 시간과, 렌더 lane이 막힌 시간. 둘은 다르다. `Late`는 드라이버 시간의 일부만 기다린다. 드라이버 시간에는 장치 셰이더의 첫 생성도 넣는다. D3D11과 Vulkan은 그 호출에서도 일을 한다.
- 셰이더 타입 이름, 머티리얼 묶음 id, 정점 입력 타입, 퍼뮤테이션.

### 4.1 기록하는 자리(PPD9)

기록은 `PipelineCreationLog`(RenderBase) 하나에 모은다. `EngineRenderResources`가 갖고, 자기가 여는 셰이더 집합에 `ShaderSetDesc::pipelineLog`로 건다. 파이프라인을 만드는 코드는 모두 셰이더 집합을 들고 있으므로 `ShaderSet::PipelineLog()`에서 찾는다.
- 캐시마다 통계를 두지 않는다. 캐시 주인이 넷이고(장면 lane, 도우미 작업, 텍스처 미리보기, Sandbox 화면) UI는 캐시가 없어서, 캐시에 두면 합계를 아무도 모른다.
- 기록이 걸리지 않은 집합(시험이 직접 연 집합)은 재지 않는다. 시간도 읽지 않는다.

UI는 `PipelineCreationTimer`로 잰다(`CreateUiPipeline`, UI 머티리얼 파이프라인). 캐시는 렌더 lane과 작업 스레드가 함께 쓰는 `MakePipeline` 하나에서 재고, 누가 기다렸는지를 안 뒤에 원인을 정해 잠금 밖에서 적는다. 적중은 재지 않는다.

Metal 장치 안의 화면 형식 변형(`MetalResources.mm` `PipelineStateFor`, `MetalFrame.mm` `CopyPipelineFor`)은 셰이더 집합을 거치지 않아 잡히지 않는다. Mac 빌드를 확인할 수 있을 때 PPW8에서 넣는다.

### 4.2 통계와 경고

| 값 | 뜻 |
|---|---|
| `created[원인]`, `failed` | 만든 수와 실패한 수. 캐시는 거절된 것을 기억하므로(5.2절) 한 번만 센다 |
| `driverNanoseconds`, `driverNanosecondsMax` | 드라이버 시간의 합과 최댓값 |
| `blockedNanoseconds`, `blockedNanosecondsMax` | 렌더 lane이 막힌 시간의 합과 최댓값 |
| `hitches` | 한도를 넘게 막힌 수 |
| `creatingFrames`, `creatingFrameNanoseconds` | 파이프라인을 만든 프레임의 수와 lane 시간 합 |
| `creatingBlockedNanoseconds` | 그 프레임들 안에서 막힌 시간 합 |
| `firstUses` | 미리 만든 것 가운데 그리는 데 쓴 수 |
| `firstUseFrames`, `firstUseFrameNanoseconds` | 만들지는 않았지만 미리 만든 것을 처음 쓴 프레임의 수와 lane 시간 합 |
| `quietFrames`, `quietFrameNanoseconds` | 만들지도, 미리 만든 것을 처음 쓰지도 않은 프레임의 수와 lane 시간 합 |

- 렌더 lane이 `render.pipeline.hitch_threshold_ms`(기본 20) 이상 막히면 `hitches`를 늘리고 Warning을 남긴다. 처음 8번은 모두, 그 뒤로는 60번에 한 번 적는다(RenderBase 5.7절 느린 프레임 진단과 같은 규칙). 0이면 경고하지 않는다.
- 가장 느린 20개는 기록 전체를 남긴다. 드라이버 시간이 긴 것이 앞이다. 실패한 만들기도 넣는다. 이름은 사본이다. 집합이 바뀌면 라이브러리의 이름이 사라진다.
- `Prewarm`은 막힌 시간이 0이고 프레임 번호도 0이다. `Late`의 막힌 시간은 기다린 시간이며, 기다리다 렌더 lane이 직접 만들었으면 만든 시간도 더한다.
- 집합이 회수되어 그만둔 것은 만든 수에도 실패에도 넣지 않는다.
- 모든 시간은 ns다(잰 값).

### 4.3 프레임 시간

lane 렌더러(`SceneLaneRenderer`, `UiLaneRenderer`, 미리보기, Sandbox 화면)는 프레임을 그리는 동안 `PipelineCreationFrame`을 연다. 같은 프레임 번호의 시간은 더하고, 다음 번호가 오면 앞 프레임을 닫아 위 표의 만든 프레임이나 조용한 프레임에 넣는다.

드라이버가 컴파일을 첫 그리기까지 미루면 생성 호출은 짧고 첫 사용이 길다(10장 D3D11). 지금은 만든 프레임이 곧 처음 쓴 프레임이므로 다음 둘을 견주면 드러난다.
- 만든 프레임의 평균에서 막힌 시간을 뺀 값: `(creatingFrameNanoseconds - creatingBlockedNanoseconds) / creatingFrames`
- 조용한 프레임의 평균: `quietFrameNanoseconds / quietFrames`

새 물체를 올리는 비용도 앞의 값에 들어가므로, 차이가 크면 같은 장면을 D3D12와 견준다. 미리 만든 파이프라인은 만든 때와 처음 쓰는 때가 다르다. 처음 쓴 프레임은 첫 사용 프레임으로 따로 세고(`firstUseFrames`), 그 평균을 조용한 프레임과 견준다. 한 프레임에 만들기와 첫 사용이 함께 있으면 만든 프레임이다.

프레임 밖에서 만든 것(lane 시작, 도우미 작업)은 프레임 번호 0으로 적고 프레임 통계에 넣지 않는다.

### 4.4 보고

- `EngineRenderResources::Retire`는 만든 것이 있으면 Info 한 줄로 합계를 남긴다.
- `render.pipeline.report`를 켜면 렌더 lane이 다음 프레임에 합계, 4.3절의 세 평균, 가장 느린 20개를 한 번 적는다. 껐다가 켜면 다시 적는다. 명령이 아니라 변수인 까닭: 기록은 렌더 lane에 있고, 설정은 이미 프레임 꾸러미로 그곳에 간다. 전역 목록을 두지 않아도 된다.

### 4.5 기준 측정

기준 측정은 드라이버 캐시를 비운 상태와 채운 상태를 나누어 한다. 비우는 방법과 장치는 측정 기록에 적는다. D3D12는 개발자 모드의 `ShaderCacheControl`로 비울 수 있다. 드라이버 캐시를 비우지 못한 측정은 "첫 실행"이라고 부르지 않는다.
