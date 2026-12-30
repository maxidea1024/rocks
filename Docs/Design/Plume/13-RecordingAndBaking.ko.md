# 13. 기록과 굽기

## 13.1 `PlumeRecording`(UE Sim Cache)

시뮬레이션 결과를 프레임별로 저장해 나중에 그대로 재생하는 자산이다. 용도: 비싼 효과(유체·대량 입자)를 미리 계산해 두고 재생, 컷신 결정성, 효과 비교 시험, 디버그.

| 항목 | 내용 | UE |
|---|---|---|
| 기록 대상 | 시스템 인스턴스 하나의 시스템·이미터·입자 데이터셋 전부(기본값 — UE와 같다), 렌더러가 쓰는 속성만(기록 크기 축소), 또는 고른 속성만 | `FNiagaraSimCacheCreateParameters`(`AttributeCaptureMode`) |
| 프레임 | 시작 시간, 간격, 프레임 수. 재생은 프레임 사이 보간(위치·회전·색 등 보간 가능 속성만, 영속 ID로 짝) | 같음 |
| 포트 데이터 | 포트가 기록 hook을 구현하면 포트 상태도 기록(렌더 타깃·동적 메시·격자) | `UNiagaraSimCacheCustomStorageInterface`, `NDIRenderTargetSimCacheData` |
| 압축 | 성분별 양자화(위치 tile 상대 16-bit 선택) + Compression 모듈의 공용 압축(메모리 "No duplicate shared utilities") | UE는 압축 옵션 별도 |
| 재생 | `EffectComponent.recording`을 정하면 VM 대신 기록에서 데이터셋을 채운다. 렌더러는 그대로 동작 | `SetSimCache` |
| 비교 | 두 기록을 속성별 허용 오차로 비교(시험·회귀용) | `NiagaraSimCacheCompare.h` |
| 내보내기 | JSON(속성 이름·프레임별 값) | `NiagaraSimCacheJson.h` |
| 기록 방법 | 편집기(시스템 편집기·기록 보기), 게임(개발 빌드 명령·Sparks API), 컷신 굽기 | 함수 라이브러리, Sequencer 트랙 |

기록은 같은 컴파일 결과(layout 해시)에서만 재생한다. layout이 다르면 재생을 거부하고 오류 로그를 낸다(조용히 틀린 값 재생 금지).

## 13.2 기록 재생 포트

`RecordingReaderPort`(UE SimCacheReader DI)로 다른 효과가 기록 데이터를 입력으로 읽을 수 있다(예: 미리 계산한 연기 위에 실시간 불꽃).

## 13.3 `PlumeBaker`

효과를 다른 자산으로 굽는다(UE Niagara Baker — `NI/Classes/NiagaraBaker*.h`, 편집기 `NIE/Private/NiagaraBaker*`).

| 출력 | 결과 자산 | 용도 |
|---|---|---|
| 2D 텍스처(flipbook) | `Texture2D`(프레임 격자) | 저사양용 sprite flipbook |
| 볼륨 텍스처 | `VolumeTexture` | 연기 볼륨 |
| sparse volume 텍스처 | sparse volume | 후속(1.4절) |
| 정적 메시 | `StaticMesh` | 효과 형태를 메시로(파편 고정 등) |
| 기록 | `PlumeRecording` | 13.1절 |

굽기 설정(`PlumeBakerSettings`): 시작·길이·프레임 수·프레임 격자 크기·해상도, 카메라(직교·원근, 방향 6면·사용자), 굽기 출력 목록과 각 출력의 원천(장면 색·깊이·법선·사용자 렌더 타깃·속성), 미리보기 배경, 출력 경로 규칙(`{AssetFolder}/{AssetName}_{OutputName}` 같은 토큰 — UE와 같은 토큰).

굽기는 편집기 전용 기능이다. 화면 밖 렌더는 Renderer RS14 viewport 대상(offscreen view) 위에서 한다.

## 13.4 결정성과 기록

결정성 시스템(8.10절)은 같은 입력에서 같은 기록을 만든다. 시험은 기록 두 번 → 비교 0 차이로 이를 확인한다(22.2절).
