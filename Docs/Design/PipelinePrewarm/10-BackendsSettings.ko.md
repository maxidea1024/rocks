# 파이프라인 미리 준비 설계 — 10–11. backend별 규칙과 설정

[목차](README.ko.md)

## 10. backend별 규칙

| backend | 미리 만들기 | 비고 |
|---|---|---|
| D3D12 | 컴파일 스레드 | 기준 구현. 표의 나머지 backend는 `DeviceInfo::pipelineCompile`이 `Concurrent`가 아니면 PPW8까지 `Request`가 `Unsupported`이고 그릴 때 만든다 |
| Vulkan | 컴파일 스레드 | 여러 스레드가 `VkPipelineCache` 하나를 함께 써도 사양상 안전하다. 드라이버 안 잠금이 병목이면 스레드마다 하나씩 두고 저장할 때 합친다. 합칠 때 대상 캐시는 밖에서 잠가야 한다. 측정으로 정한다 |
| Metal | 컴파일 스레드 | 장치 안의 화면 형식 변형(4장)도 요청할 때 함께 만든다. Mac 빌드가 확인될 때까지 구현만 하고 "확인 안 됨"으로 적는다 |
| D3D11 | PPW1 측정 뒤 결정 | 그리기 전까지 상태가 모두 정해지지 않아, 객체를 만들어도 컴파일이 끝났다고 볼 수 없다. 실제로 미루는지는 문서로 확인하지 못했으므로 첫 사용 프레임 시간(4장)으로 잰다. UE도 켜지 않는다 |
| OpenGL ES | 렌더 lane에서 나누어 | 프레임마다 `render.pipeline_prewarm.lane_budget_ms`(기본 2)까지만 만든다. 하나가 예산을 넘는 것은 막지 못한다. `KHR_parallel_shader_compile`이 있으면 완료를 물어보며 진행한다 |

## 11. 설정

| 이름 | 기본 | 뜻 |
|---|---|---|
| `render.pipeline_prewarm` | 켬 | 끄면 요청·기다림·기록을 모두 하지 않는다 |
| `render.pipeline_prewarm.unready` | `Wait` | 7.1절 |
| `render.pipeline_prewarm.threads` | 0 | 0이면 자동(5.3절) |
| `render.pipeline_prewarm.max_unused` | 2000 | 9장 |
| `render.pipeline_prewarm.record` | 켬(Development) | 사용자 기록 남기기. Shipping 기본값은 PPO2 |
| `render.pipeline_prewarm.record_max_entries` | 8192 | 8.2절 |
| `render.pipeline_prewarm.lane_budget_ms` | 2 | OpenGL ES |
| `render.pipeline_prewarm.retry_failed` | 끔 | 거짓에서 참으로 바꾸면 실패로 기억한 항목을 한 번 지운다(5.2절) |
| `render.pipeline_prewarm.engine_compute` | 켬 | 엔진과 플러그인의 compute를 셰이더 집합이 열릴 때 모두 미리 만든다(5b장) |
| `render.pipeline.hitch_threshold_ms` | 20 | 4.2절 |
| `render.pipeline.report` | 끔 | 켜면 지금까지의 기록을 한 번 적는다(4.4절) |
