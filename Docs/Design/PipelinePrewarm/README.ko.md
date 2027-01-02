# 파이프라인 미리 준비(PipelinePrewarm) 설계

기준일: 2027-01-02, 개정 8(PPW3 확인 중, PPW3b 구현 중). PPW1과 PPW2를 구현했다(실제 GPU 실행은 묶음 빌드에서 한다). 구현은 렌더 세션이 맡는다.

처음 그리는 파이프라인을 드라이버가 컴파일하는 동안 프레임이 멈추는 문제를 없앤다. [RenderBase 9.7절](../RenderBase/09-ShaderRuntime.ko.md)이 후속으로 남긴 `PipelinePrewarm`, 사용 기록 파일, 드라이버 캐시 연계를 이 문서가 정한다.

- Rocks 근거: `origin/feature/engine-runtime` 4737e787eb. 경로는 `Engine/Source/Runtime/` 기준이고, `Task/`와 `Platform/`은 `Core/Source/Runtime/` 아래다.
- UE 근거: UE 5.8.4 로컬 클론 f45729c0b6f0. 경로는 `Engine/Source/Runtime/` 기준이다.
- 결정은 PPD, 단계는 PPW, 정할 것은 PPO로 적는다.

## 목차

| 장 | 내용 |
|---|---|
| [1–3. 문제, 목표와 범위, UE 대응](01-Problem.ko.md) | 막힘의 원인, 하는 일과 하지 않는 일, UE 5.8 방식 |
| [4. 측정(PPW1)](04-Measurement.ko.md) | 만들기 기록, 통계와 경고, 프레임 시간 |
| [5. 잠금 밖 컴파일과 컴파일 큐(PPW2·PPW3)](05-CompileQueue.ko.md) | 장치의 잠금, 캐시 항목의 상태와 키, 큐와 스레드, 종료 |
| [5b. 엔진 compute 미리 만들기(PPW3b)](05b-EngineCompute.ko.md) | 무엇을 언제 요청하는가, 설정, 완료 조건 |
| [6. 장면에서 모으기(PPW4)](06-Collection.ko.md) | 그리기와 같은 함수로 요청 만들기, pass 설정, 후보 항목 |
| [7. 준비 전 정책(PPW5)](07-UnreadyPolicy.ko.md) | 기다리는 물체, 이미 보이는 물체, 캐시된 그림, 진행 상황 |
| [8–9. 사용 기록 파일과 드라이버 캐시(PPW6·PPW7)](08-UsageFile.ko.md) | 내용, 두 파일, 시작, 메모리 상한 |
| [10–11. backend별 규칙과 설정](10-BackendsSettings.ko.md) | 장치마다 미리 만드는 방법, CVar |
| [12–15. 단계, 시험, 정할 것](12-StagesTests.ko.md) | 단계와 완료 기준, 시험, PPO, 다른 문서 개정 |
| [16. 개정 기록](16-Revisions.ko.md) |  |
