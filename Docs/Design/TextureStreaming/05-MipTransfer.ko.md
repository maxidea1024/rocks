## 5. mip 전송

### 5.1 단계

텍스처 하나의 전송은 다음 단계를 거친다.
- 진행은 완료 이벤트로만 한다: 읽기마다의 완료 callback과 렌더 lane 작업의 완료다. 둘 다 전송에 표시만 하고, 다음 단계는 게임 lane이 프레임마다 부르는 `Update`가 낸다(5.6절). fence를 기다리는 단계는 없다. 같은 queue의 제출 순서가 업로드를 그리기보다 앞에 두고, staging과 옛 텍스처의 회수는 pool과 `Retire`가 fence로 한다.

| 단계 | 실행하는 곳 | 올림 | 내림 |
|---|---|---|---|
| 1 승인 | 게임 lane | 임시 peak·staging·업로드 예산 승인. 실패하면 다음 프레임으로 미룬다 | 임시 peak 승인 |
| 2 읽기 | 게임 lane이 내고 IO가 채운다 | staging을 확보하고, 올릴 mip마다 소스(`StreamedBulk`)에 읽기를 낸다. 소스는 검증한 byte를 staging에 쓴다(5.4절) | 없음 |
| 3 검증 | IO 완료 worker | `StreamedBulk`가 덮는 sidecar 블록의 해시로 검증한다. 다르면 `CorruptData`로 끝낸다(TX01) | 없음 |
| 4 할당 | 렌더 lane | 새 mip 수의 장치 텍스처를 만든다. 읽기가 모두 끝난 뒤라 구+신이 함께 있는 시간이 짧고, 취소된 전송은 장치 자원을 만들지 않는다 | 새 작은 텍스처를 만든다 |
| 5 기록 | 렌더 lane(4와 같은 작업) | 공유 mip을 옛 텍스처에서 새 텍스처로 GPU 복사하고, 새 mip을 staging에서 올린다. 둘 다 업로드 기록에 쌓여 다음 프레임보다 먼저 실행된다 | 공유 mip GPU 복사 |
| 6 게시 | 렌더 lane(4와 같은 작업) | 렌더 handle이 가리키는 장치 텍스처를 바꾸고 옛 텍스처를 `Retire`한다. lane 작업은 프레임과 프레임 사이에 돌므로 프레임 경계의 게시다 | 같다 |
| 7 정리 | 렌더 lane | staging을 놓고(pool이 업로드 fence 뒤에 다시 쓴다), 완료를 통지한다(상주 mip 수) | 완료 통지 |

- **resident 선언.** 기록은 같은 graphics queue 순서로 그래프보다 먼저 제출된다. 그 뒤에 게시하므로 이후의 그리기는 업로드된 mip을 본다. 그래서 "IO 완료만으로 resident 선언 금지"(계획 9.5절)를 지킨다. copy queue를 쓰는 후속 전략은 cross-queue fence 완료 이벤트 뒤에 게시한다.
- **게임 쪽 상주 수.** 완료 통지를 받은 뒤 갱신한다. 취소되면 요청 수를 상주 수로 되돌린다(UE와 같은 두 사본 방식).

### 5.2 취소와 세대

- 요청 식별은 (asset revision, device generation, 요청 generation)이다.
- **취소는 표시만 한다.** 진행 중 IO·GPU 작업이 완료 이벤트(성공이든 오류든)를 보낸 뒤, 그 단계의 취소 처리가 자원을 정리한다. 정리 순서는 IO 목적지(staging)를 쓰는 쪽이 먼저, 할당 쪽이 나중이다(UE와 같다).
- **늦은 결과.** IO 완료나 업로드 완료가 오면 식별자를 현재 요청과 대조한다. 다르면 게시하지 않고 정리만 한다. 제출된 업로드는 취소만으로 staging을 돌려주지 않고 fence 완료(또는 장치 손실 오류 완료)까지 보존한다(계획 9.5절).
- **부분 성공.** 계획상 취소(목표 변경)에만 허용한다. asset revision과 device generation이 그대로이고 업로드 기록이 이미 제출되었으면, 게시를 끝내고 완료로 보고한다. 장치 텍스처와 게임 쪽 상태를 맞추기 위해서다(UE와 같은 판단). revision이나 device가 바뀐 취소는 절대 게시하지 않는다(TX04 stale 게시 0).
- **asset revision 교체(재임포트).** 진행 중 전송을 모두 취소한다. 공유 mip을 GPU 복사하지 않는다(내용이 다르다). 새 메타의 상주 꼬리로 새 자원을 만들고, 바인딩 snapshot을 그 자원으로 게시한 뒤 다시 계획한다.
- **장치 손실.** GX7이 기다리는 쪽을 오류 완료로 깨운다. 진행 중 전송은 오류 완료로 정리 단계까지 진행한다.
  - 예산 회계(임시 peak·staging)를 0으로 되돌린다.
  - 게임 쪽 상주 수를 상주 꼬리로 되돌린다.
  - 새 장치에서 상주 꼬리부터 다시 만든다(RenderBase 6.2절 장치 재생성).
  - 승인된 pin은 새 장치에서 다시 승인한다. 실패하면 owner에게 통지한다.

### 5.3 바인딩 snapshot과 셰이더 쪽 규칙

**snapshot.**
- 렌더 lane은 텍스처마다 `{물리 텍스처, logicalExtent, logicalMipCount, residentBaseMip, residentMipCount, generation}`을 프레임 경계에서 게시한다(계획 9.5절).
- 프레임 packet과 재질·파라미터 묶음은 논리 handle(`RenderHandle`)만 든다. 그래프를 구성할 때 그 프레임의 snapshot으로 물리 텍스처를 찾아 import한다(RenderBase 7.4절).
- 게시 전에 구성된 그래프는 구 텍스처의 lease를 이미 잡고 있으므로, `Retire`가 그 그래프를 깨지 않는다.

**descriptor.**
- descriptor를 제자리에서 덮어쓰지 않는다. 프레임 slot이 2–3개라 이전 프레임이 아직 GPU에서 읽고 있기 때문이다.
- 비-bindless 바인딩(지금 규약)은 기록 때 snapshot의 물리 텍스처로 descriptor table·set을 만든다. 그래서 교체가 따로 필요 없다.
- 후속 bindless에서는 게시마다 새 descriptor index를 쓰고 옛 index는 GX7 fence 뒤에 회수한다. UE D3D12도 GPU가 쓰는 heap을 바꾸지 않는다.

**크기·mip 질의.**
- 셰이더의 텍스처 크기 질의와 재질의 텍스처 크기 입력은 논리 크기를 쓴다. 논리 크기는 텍스처마다 바뀌지 않는 값이라 파라미터 묶음의 상수로 둔다. 교체 때 상수 블록을 다시 쓰지 않는다.
- 명시 LOD 표본과 정수 `Load`는 셰이더 helper를 거친다.
  - helper는 `residentBaseMip = log2(논리 폭 ÷ textureSize(t, 0).x)`를 셰이더에서 계산한다. 논리 mip을 상주 구간으로 clamp한 뒤 물리 mip(= 논리 − residentBaseMip)으로 바꾼다.
  - `textureSize`는 모든 형식(HLSL `GetDimensions`, ESSL 3.x `textureSize`)에 있다. GLES uniform 에뮬레이션 수도 늘지 않는다.
- helper 없이 쓰는 명시 LOD·`Load`가 스트리밍 텍스처에 쓰이면 셰이더 컴파일 때 진단한다. 그런 텍스처는 "전체 상주 전용"으로 표시해 비스트리밍으로 돌린다. UE가 이 변환을 하는지는 확인하지 못했다(미확인).
- 도함수 기반 표본은 하드웨어가 상주 mip 안에서 고르므로 변환이 필요 없다.
- 모든 표본에 일률 sampling bias를 걸지 않는다(계획 9.5절).

### 5.4 staging pool과 IO

- 스트리밍 staging pool은 프레임 업로드 ring(GX8)과 따로 둔다. 2K BC3 텍스처의 mip 하나가 수 MB이므로 프레임 ring에 맞지 않는다.
- 할당 대상은 IO 목적지로 직접 쓸 수 있는 CPU 가시 메모리다. RenderBase 6.5절의 4 KiB 정렬과 맞물려, 압축도 검증도 없는 덩어리는 staging에 바로 읽을 수 있다. 지금의 `StreamedBulk`는 그렇게 하지 않는다: 해시를 블록 단위로 확인하려고 요청 범위를 덮는 블록들을 자기 scratch 메모리에 읽고, 확인한 뒤 staging에 복사한다. 그래서 읽는 동안 같은 크기의 CPU 메모리가 하나 더 든다. 패키지 압축이 있으면 CPU 버퍼(decode staging 예산)에 읽고, Core 압축 모듈이 staging에 해제한다.
- OpenGL ES는 staging이 CPU 메모리다.
  - 업로드는 `glTexSubImage*`, 블록 압축은 `glCompressedTexSubImage*`다.
  - client 메모리 업로드는 호출이 반환되면 staging을 다시 써도 된다.
  - 업로드를 pixel buffer object로 바꾸면 그 staging은 fence 뒤에 회수한다.
- staging에서 텍스처로 가는 복사는 바로 하는 것이 기본이다. 배치가 장치 규칙에 맞지 않으면 프레임 업로드 ring에 옮겨 올린다. ring이 가득 차 있으면 앞 업로드의 fence를 기다릴 수 있다.
  - D3D12: 행의 byte 수가 256의 배수이고 slice마다의 시작이 512 byte 정렬이면 바로 복사한다. RGBA8은 폭 64, BC7·BC3은 폭 64, BC1은 폭 128부터다. 그보다 작은 mip은 ring을 거치지만 작다.
  - Vulkan: 시작이 texel 블록 크기의 정렬이면 바로 복사한다. 전송은 512 byte 정렬로 놓으므로 블록 크기가 2의 거듭제곱인 형식은 늘 그렇다(3채널 형식만 ring을 거칠 수 있다).
- 회수는 업로드 fence 완료 뒤다. 크기 상한은 4.5절 IO·decode staging 예산이다.
- IO 우선순위는 로드 우선순위(4.7절)로 정한다. 비동기 파일 읽기는 Core `Platform/AsyncFile.h`와 `Task/AsyncIoEvent.h`를 쓴다(중복 구현 금지). 덩어리가 패키지 안인지 별도 파일인지는 AssetSystem A1이 정한다.
- IO·hash 실패는 그 전송을 오류로 끝낸다. 그 텍스처는 현재 상주 상태를 유지하고 실패 상한(4.7절)에 기록한다. 상주 꼬리 실패는 4.6절 fallback이다.
- 선택 mip 읽기(`AssetManager::OpenStreamedBulk`의 Optional entry)의 오류는 둘로 나눈다(AssetSystem 21.1절 5).
  - `NotFound`(가용 상태 Absent — IO 없음)는 "선택 mip 없음"이다. 오류로 세지 않고 실패 상한에도 넣지 않는다. 4.3절 규칙으로 `maxMips`가 N − O로 내려가 다시 요청하지 않는다.
  - `CorruptData`(가용 상태 Corrupt, 또는 열기 검증 실패)는 실패 상한(4.7절)에 그 구간을 기록한다. 진단에 `(optional mip)`을 붙인다.

### 5.5 종류별

- 2D: 재할당 전략 그대로다.
- 2DArray: 같은 단계다. 한 mip 덩어리가 모든 slice를 담고(RenderBase 6.5절 mip-major), 업로드는 slice별 subresource 기록이다.
- Volume: 같은 단계다. mip 하나가 subresource 하나(전체 depth)다.
- Cube·CubeArray: 1차는 비스트리밍이다. 6.5절 배치는 스트리밍할 수 있는 형태이므로 후속에서 다시 본다(결정 T5).

### 5.6 TS2 구현

TS2는 다섯 단계로 나눈다. 앞의 것이 뒤의 것의 기반이다.

| 단계 | 내용 |
|---|---|
| TS2a | 장치: `Device::CopyTextureMips`(GX4). 렌더 handle: `RenderHandleTable::ExchangeTexture`. 쿠킹 텍스처를 일부 mip만으로 만들기 |
| TS2b | 전송 하나의 진행(`MipTransferQueue`): 읽기, 취소, 세대, 실패, 렌더 lane 작업, 완료 통지 |
| TS2c | World 연결(WorldIntegration): 텍스처 캐시와 상주 계획의 등록, 사용 기록, 관찰 지점, worker 작업, 선택 mip, 품질 등급, CVar |
| TS2d | 셰이더: 명시 LOD 변환, "전체 상주 전용" 표시. 렌더러의 그린 신호 |
| TS2e | 화면 시험(mip별 색 텍스처의 올림·내림 픽셀 대조)과 측정 |

**`CopyTextureMips`.** `CopyTextureMips(대상, 대상 첫 mip, 원본, 원본 첫 mip, mip 수)`는 mip 구간을 모든 slice·깊이 면과 함께 복사한다.
- 프레임 기록이 아니라 업로드 기록에 쌓는다. `UploadTextureFromStaging`과 같은 목록이라 부른 순서대로 실행되고, 다음 제출보다 앞선다. 그래서 프레임 밖(렌더 lane의 자원 작업)에서 부를 수 있고, 상태는 업로드처럼 제출한 상태에서 바꿨다가 되돌린다.
- 두 텍스처는 차원·형식·slice 수가 같고, 짝이 되는 mip의 크기가 같아야 한다. view, MSAA, 여러 plane, 렌더 타깃과 깊이 타깃은 받지 않는다. 같은 텍스처끼리의 복사도 받지 않는다.
- 색과 블록 압축 형식만 받는다. 깊이 형식의 텍스처는 스트리밍하지 않는다.
- OpenGL ES는 3.2의 `glCopyImageSubData`를 mip마다 부른다. 압축 형식도 된다.

**내용을 나중에 채우는 텍스처(`TextureDesc::deferredContents`).** 지금의 `CreateTexture`는 Sampled 텍스처에 초기 픽셀 전체를 요구한다. 전송은 공유 mip을 GPU에서 복사하므로 그 픽셀이 CPU에 없다.
- 이 칸이 참이면 초기 픽셀 없이 만든다. 픽셀을 함께 주면 `InvalidArgument`다. 렌더 타깃·깊이·Storage 텍스처는 원래 초기 픽셀이 없으므로 이 칸의 영향을 받지 않는다.
- 만든 뒤의 상태는 셰이더 읽기다. 초기 픽셀로 만든 텍스처와 같으므로 그 뒤의 전이와 import 선언이 달라지지 않는다.
- 올리거나 복사하지 않은 mip의 내용은 정해지지 않는다. 전송은 새 텍스처의 모든 mip을 채운 뒤에 게시한다.
- 용도 비트(`TextureUsage`)가 아니라 따로 둔 칸인 까닭: 장치 자원의 용도가 아니라 만드는 방법이다. view 규칙과 상태 추적은 용도만 본다.

**`ExchangeTexture`.** Ready인 handle이 가리키는 장치 텍스처를 바꾸고 옛 것을 돌려준다. 옛 것의 `Retire`는 부른 쪽이 한다.
- handle 값은 바뀌지 않는다. 그래서 프레임 packet, 머티리얼의 텍스처 표, UI 등록을 다시 만들지 않는다. 그리는 쪽은 프레임마다 handle로 장치 텍스처를 찾는다.
- lease가 남아 있으면 `Busy`다. 렌더 그래프는 프레임 작업이 끝날 때 lease를 놓으므로, 프레임 사이의 작업에서는 lease가 없다. 전송은 장치 텍스처를 만들기 전에 lease를 먼저 보고, 있으면 실패로 끝내지 않고 다음 lane 작업에서 다시 한다.
- Retire 대행자(`RenderRetireSink`)가 있는 handle은 `InvalidArgument`다. 그 장치 자원의 소유자가 따로 있다.

**`MipTransferQueue`(TS2b).** 전송 하나를 `Begin`으로 시작하고 결과를 `Update`로 받는다. 모든 함수는 게임 lane에서 부른다.

| 단계 | 넘어가는 때 | 하는 일 |
|---|---|---|
| 읽는 중 | `Begin` | 새 mip들을 staging 하나에 512 byte 정렬로 잇고, mip마다 읽기를 하나 낸다. 내림은 읽기가 없어 바로 다음 단계다 |
| 넘길 차례 | 마지막 읽기의 완료 callback | 표시만 한다 |
| lane | `Update` | 렌더 lane 작업을 낸다. 오류나 취소가 있으면 내지 않고 끝낸다 |
| 끝남 | lane 작업(또는 `Update`) | 다음 `Update`가 결과를 한 번 준다 |

- **렌더 lane 작업을 callback이 아니라 `Update`가 내는 까닭.** Inline 모드의 lane은 작업을 낸 스레드에서 돈다. IO worker가 내면 장치를 소유하지 않은 스레드가 장치를 부른다. 읽기가 끝난 뒤 다음 프레임까지 기다리지만, 게시는 어차피 프레임 사이에 한다.
- **읽는 곳.** `RenderStreamSource`로 읽는다. 조각 번호는 전체 사슬의 mip 번호다. 그래서 이 모듈은 에셋 런타임을 부르지 않고, 시험은 메모리로 읽는다. 실제 소스는 World 연결(TS2c)이 `StreamedBulk`로 만든다. 큐는 결과를 줄 때 `OnRendererReleased`를 한 번 부른다. `Begin`이 실패하면 부르지 않는다.
- **읽기 실패.** 첫 오류를 결과로 준다. 남은 읽기는 취소를 요청하고, 모두 끝난 뒤에 staging을 놓는다. `Read`가 바로 돌려준 실패도 같은 길로 온다. 그래서 부른 쪽은 읽기 오류를 한 곳에서만 다룬다.
- **staging이 모자람.** `Begin`이 `CapacityExceeded`이고 아무것도 시작하지 않는다. 다음 프레임에 다시 부른다. 새 mip이 예산 전체보다 크면 기다려도 자리가 나지 않으므로 `InvalidArgument`다. 부른 쪽은 이것을 계획에 실패로 알려(`ReportFailure`) 같은 요청이 매 프레임 되풀이되지 않게 한다.
- **블록 압축의 크기.** 새 텍스처의 가장 큰 mip은 폭과 높이가 블록 크기의 배수여야 한다(D3D의 규칙이다). 아니면 `Begin`이 `InvalidArgument`다. 정사각 2의 거듭제곱 텍스처는 4×4까지 줄일 수 있다. TS2c는 등록할 때 그런 mip을 상주 하한 아래로 넣는다.
- **취소.** 읽는 중이면 읽기가 끝난 뒤에, 넘길 차례면 다음 `Update`에서 끝난다. lane 작업은 시작할 때 취소 표시를 한 번 본다. 그 뒤의 취소는 성공으로 끝난다(5.2절의 부분 성공). 취소한 전송은 장치 텍스처를 만들지 않는다.
- **lease.** 옛 텍스처의 lease가 남아 있으면 장치 텍스처를 만들지 않고 "넘길 차례"로 되돌린다. 다음 `Update`가 다시 낸다. lane에서 바로 다시 내면 lease가 풀릴 때까지 lane이 헛돈다.
- **게시하지 못한 전송.** 텍스처가 회수되었거나 장치가 실패하면 만든 텍스처를 놓고 오류를 준다. 회수는 늘 `StaleHandle`이다. `NotFound`는 소스에 그 mip이 없다는 뜻으로만 쓴다(5.4절의 선택 mip). handle은 옛 텍스처를 그대로 가리키고, 결과의 상주 수는 시작할 때의 값이다.
- **세대.** 큐는 asset revision을 모른다. 판이 바뀌면 캐시가 새 handle을 만들므로, 옛 handle의 전송이 새 판의 텍스처를 바꿀 수 없다. 옛 handle은 회수되고 그 전송은 오류로 끝난다.
- **끝내기.** `CancelAll`, `WaitForReads`, `Update`, lane의 `Drain`, `Update`의 순서다. 결과를 받지 않은 전송이 남은 채 큐를 없애면 `Fatal`이다. IO가 staging에 쓰고 있을 수 있기 때문이다.

**장치 텍스처를 worker에서 만들지 않는 까닭.** UE는 장치가 지원하면 비동기로 만든다. `concurrentResourceCreation`인 장치에서는 여기서도 할 수 있지만, OpenGL ES는 할 수 없어 경로가 둘이 된다. 먼저 렌더 lane에서 만들고, TS2e에서 그 시간을 잰다. 한 프레임에 0.5 ms를 넘으면 worker로 옮긴다.

**장치 할당 크기(GX1).** TS3으로 옮긴다. 예산을 강제하는 단계에서만 쓴다. TS2의 계획은 쿠킹 mip의 byte 합을 쓴다.

**읽을 수 없는 텍스처.** 스트리밍 mip이 sidecar가 아니라 패키지 안에 있으면(`OpenStreamedBulk`가 `Unsupported`) 전체를 상주시킨다. 저장하지 않은 편집 중의 텍스처와 메모리로 만든 텍스처가 그렇다.

### 5.7 TS2c 구현: World 연결

TS2c는 텍스처 캐시, 상주 계획, 전송 큐를 잇고 장면에서 사용 기록과 관찰 지점을 모은다. 여섯 단계로 나눈다.

| 단계 | 내용 |
|---|---|
| TS2c1 | 메시 쿠킹이 슬롯의 UV 밀도(`MeshUvDensity`)를 채운다. 지금은 칸만 있다 |
| TS2c2 | `TextureStreamer`: 계획과 전송 큐를 갖고 프레임마다 진행한다 |
| TS2c3 | `TextureRenderCache`가 상주 꼬리만 올리고 등록한다. 전체가 필요한 사용자를 나눈다 |
| TS2c4 | 장면의 사용 기록과 관찰 지점 |
| TS2c5 | CVar, 품질 등급, 선택 mip |
| TS2c6 | 머티리얼의 표본 배율(`textureSamplingScales`)을 번역이 채운다. 지금은 칸만 있다 |

**켜는 때.** CVar `r.textureStreaming.enable`의 기본값은 TS2d가 끝날 때까지 거짓이다. 명시 LOD 표본이 아직 물리 mip을 그대로 읽으므로, 그 전에 켜면 명시 LOD를 쓰는 머티리얼이 더 흐린 mip을 읽는다. 꺼져 있으면 모든 텍스처를 지금처럼 전체 올리고, 사용 기록도 만들지 않는다.

#### 5.7.1 슬롯의 UV 밀도(TS2c1)

밀도는 UV 1이 메시 공간에서 몇 cm인지다. 텍스처가 화면에서 필요로 하는 texel 수는 `밀도 × 화면 크기 ÷ 거리`다(4.2절).
- 식은 UE `FUVDensityAccumulator`와 같다. 삼각형마다 √(넓이 ÷ UV 넓이)를 구해 정렬하고, 양 끝 10%를 버린 뒤 √넓이로 가중 평균한다. 넓이나 UV 넓이가 거의 0인 삼각형은 세지 않는다.
- 슬롯 하나의 값은 그 슬롯을 쓰는 모든 LOD의 섹션을 합친 가중 평균이다. LOD의 가중치는 같다(UE와 같다).
- `overrideDensities`가 참인 슬롯은 바꾸지 않는다. UV가 없는 채널은 0이다.
- 결과는 쿠킹한 메시의 `materialSlots[].uvDensity`에 쓴다. 저장한 에셋은 바꾸지 않는다. 정적 메시와 스킨 메시의 쿠킹 버전을 하나씩 올린다.
- Polyte의 섹션 밀도(`MeshPolyte::uvDensities`)는 그대로 둔다. 변위의 mip만 정하므로 넓이의 비로 충분하고, 바꾸면 화면이 달라진다.

#### 5.7.2 `TextureStreamer`(TS2c2)

WorldIntegration의 클래스다. `ResidencyPlanner`와 `MipTransferQueue`를 하나씩 갖는다. 렌더 lane 하나에 하나다. 모든 함수는 게임 lane에서 부른다.

```cpp
TextureStreamer streamer(allocator, scheduler, lane, device);
auto id = streamer.Add({.handle = handle, .fullDesc = desc, .streaming = planned,
                        .residentMips = tail, .source = source});
auto use = streamer.AddUse(id.Value(), useDesc);
streamer.Tick({.viewpoints = viewpoints, .frame = frame});   // 프레임마다 한 번
streamer.Remove(id.Value());                                 // handle을 Retire하기 전에
```

**프레임 하나의 순서.** `Tick`은 이렇게 한다.
1. 앞 프레임이 worker에 낸 계산 작업을 기다린다. 보통은 이미 끝나 있다. 끝나지 않았으면 부른 스레드가 거든다. 그래서 결과가 작업의 빠르기에 따라 달라지지 않는다.
2. 전송 큐의 `Update`로 끝난 전송을 받아 계획에 적는다(`SetResidency`, `ReportFailure`).
3. 계산이 끝났으면 취소, 내림, 올림의 순서로 전송을 시작한다.
4. 모아 둔 변경(더하기, 빼기, 사용 기록)을 계획에 넣는다.
5. 계산이 끝난 상태면 `Begin`을, 아니면 다음 조각을 worker 작업으로 낸다.

계획은 worker 작업이 도는 동안 부를 수 없다. 그래서 `Add`, `AddUse`, `UpdateUse`, `RemoveUse`, `Remove`는 자기 테이블만 바꾸고, 바뀐 것을 4번에서 한꺼번에 넣는다. 같은 기록을 한 프레임에 여러 번 바꾸면 마지막 값만 넣는다.

**`Remove`.** 그 텍스처의 전송을 취소하고 바로 돌아온다. handle은 부른 쪽이 이어서 회수해도 된다. 진행 중인 전송은 `StaleHandle`이나 `Cancelled`로 끝나고 결과는 버린다. 읽는 소스는 전송이 끝날 때까지 streamer가 쥔다.

**staging이 모자랄 때.** 올림이 `CapacityExceeded`면 그 요청에서 멈춘다. 다음 `Tick`이 같은 자리부터 잇는다. 새 계산이 끝나면 남은 요청은 버린다.

**진행 중인 전송의 표시.** 요청을 시작하면 계획에 목표를 적는다(`SetResidency(상주, 목표)`). 시작하지 못한 요청은 적지 않는다.

**끝내기.** `Shutdown`은 5.6절의 순서(`CancelAll` → `WaitForReads` → `Update` → lane `Drain` → `Update`)로 끝낸다. 텍스처 캐시의 `Shutdown`이 handle을 회수하기 전에 부른다.

#### 5.7.3 텍스처 캐시(TS2c3)

**사용자의 두 종류.** GPU 텍스처의 크기나 mip 수를 값으로 적어 두는 쪽과, 지금 있는 mip으로 표본하면 되는 쪽이 있다. 앞의 것은 상주 mip이 바뀌면 틀린 값을 쥐게 된다. 그래서 `Acquire`가 사용자의 종류를 받는다.

| `TextureUserKind` | 쓰는 곳 | 뜻 |
|---|---|---|
| `Full`(기본) | UI, 광원과 IES, 라이트맵, profile 텍스처, 도구 화면, 시험 | 모든 mip이 늘 상주한다 |
| `Streamed` | 머티리얼의 텍스처 테이블 | 상주 mip이 프레임 사이에 바뀔 수 있다 |

- `Full` 사용자가 하나라도 있는 텍스처는 스트리밍하지 않는다. 기본이 `Full`이므로, 이 규칙을 모르는 코드는 지금과 같은 텍스처를 받는다.
- 처음부터 `Full` 사용자가 있으면 지금처럼 전체를 한 번에 올린다.
- 꼬리만 있는 텍스처에 `Full` 사용자가 생기면, 전체를 올린 새 판을 옆에 만들어 바꾼다. 다시 저장한 에셋의 새 판과 같은 길이다(`next`, `PublishNext`). handle이 바뀌므로 쓰는 쪽은 이미 있는 "새 판" 처리로 새 값을 읽는다. 바꾸기 전까지 `Full` 사용자의 `Find`는 `Uploading`을 답한다. `Find`에도 종류를 넘긴다.
- `Full` 사용자가 모두 떠나면 전체가 상주한 채로 등록한다. 그 뒤에는 계획이 내린다. handle은 바뀌지 않는다.

**올리는 mip.** `Streamed` 사용자만 있고 `IsStreamingTexture`가 참이면 `max(상주 꼬리, 블록 하한)`개만 올린다. 블록 하한은 가장 큰 mip의 폭과 높이가 블록의 배수인 가장 작은 mip 수다. 5.6절의 블록 압축 규칙 때문이다. 꼬리보다 크면 desc의 `residentTailMips`도 이 값으로 올린다.
- 다음은 전체를 올린다: 스트리밍할 수 없는 텍스처, 소스를 열 수 없는 텍스처(`OpenStreamedBulk`가 `Unsupported`), 계획이 받지 않는 텍스처(`CapacityExceeded`), streamer가 없는 캐시.
- 올리는 동안의 등록은 `ResourceReady` 통지를 받은 뒤에 한다. 그 전에는 `ExchangeTexture`를 할 수 없다.

**`TextureRenderInfo`.** `width`, `height`, `mips`는 논리 값이라 바뀌지 않는다. `baseMip`은 지금 상주한 가장 큰 mip이고, `Streamed` 텍스처에서는 프레임마다 다를 수 있다. 셰이더에 상수로 넘기지 않는다.

**새 판.** 다시 저장한 텍스처의 새 판은 지금 상주한 mip 수만큼 올린다. 꼬리부터 올리면 저장할 때마다 흐려졌다 선명해진다. 바꿀 때 `ReplaceTexture`로 넘기므로 사용 기록은 그대로다. 새 판의 mip 수가 다르면 `min(지금 크기, 새 최대 크기)`에 맞춘다.

**비스트리밍 텍스처의 크기.** 캐시가 전체 상주 텍스처의 바이트 합을 세어 계획의 `nonStreamingBytes`로 준다.

#### 5.7.4 사용 기록과 관찰 지점(TS2c4)

**기록 하나는 (컴포넌트, 텍스처)다.** 한 컴포넌트의 여러 섹션이 같은 텍스처를 쓰면 계수의 최댓값으로 합친다. bounds는 컴포넌트의 world bounds다. 섹션마다 나누지 않는 것은 UE의 동적 컴포넌트와 같다.
- 계수 = max(슬롯 밀도[UV 채널] ÷ 표본 배율) × 컴포넌트 scale의 가장 큰 축이다. 배율을 모르면 UV 0의 밀도를 쓴다(UE와 같다). 밀도도 모르면(0) `FullMips`다. UE는 0을 넘겨 그 텍스처를 흐리게 두지만, 여기서는 조용히 흐려지지 않게 한다.
- 인스턴스 메시와 스플라인 메시도 컴포넌트 하나가 기록 하나다. 인스턴스 scale의 최댓값을 곱한다.
- 기록은 프리미티브를 렌더러에 보낼 때 만들고, 뺄 때 지운다. 머티리얼이나 메시가 바뀌면 다시 만든다. 움직이면 bounds만 바꾼다.
- 머티리얼의 새 판으로 텍스처 테이블이 바뀌면 그 머티리얼을 쓰는 프리미티브의 기록을 다시 만든다.

**기록을 만들지 않는 쓰임.** 데칼, 후처리, 광원 함수, 지형, Plume, UI 머티리얼처럼 크기를 재지 않는 사용자가 있다. 그런 사용자가 하나라도 있는 머티리얼의 텍스처에는 `FullMips` 기록을 하나 둔다. 이것이 없으면, 멀리 있는 메시와 가까운 데칼이 함께 쓰는 텍스처가 메시의 기록만 보고 흐려진다. `RenderSceneConnection::UseMaterial`이 사용자의 종류(잰다, 재지 않는다)를 받고, 기본은 "재지 않는다"다. 재는 쪽은 메시 프리미티브뿐이다. 데칼과 지형의 기록은 그쪽 단계에서 더한다.

**관찰 지점.** `BuildFrame`이 모은 모든 World의 view에서 만든다. 다음 `Tick`이 쓴다.
- `sampleWidth` = 출력 폭이다. temporal 경로는 mip bias로 출력 해상도 기준 표본을 고른다. Native와 Spatial 경로는 렌더 폭이다(4.1절).
- `boost` = 1 ÷ clamp(tan(가로 FOV ÷ 2), 0.2, 1) × `r.textureStreaming.boost`다. FOV 90도가 1이다.
- 직교 view는 거리로 크기가 정해지지 않는다. `orthoWidth`로 정한 등가 거리(`orthoWidth ÷ 2`)를 쓸 수 없으므로, 직교 view가 있으면 그 World의 기록을 모두 최대로 요구한다. 에디터의 평면 view가 그렇다. World마다 나누는 것은 TS4다.

**보임 신호.** TS2d까지 `drawnFramesKnown`은 거짓이다. 모두 보이는 것으로 본다.

#### 5.7.5 CVar와 품질 등급(TS2c5)

| CVar | 기본 | 뜻 |
|---|---|---|
| `r.textureStreaming.enable` | false(TS2d 뒤 true) | 실행 중에 바꾸면 끌 때는 모두 전체로, 켤 때는 등록부터 다시 한다 |
| `r.textureStreaming.pool_size_mb` | 1000 | 상주 풀 |
| `r.textureStreaming.temporary_mb` | 50 | 진행 중인 전송의 상한 |
| `r.textureStreaming.frames_per_update` | 5 | 계산 하나를 나눌 프레임 수 |
| `r.textureStreaming.mip_bias` | 0 | 모든 스트리밍 텍스처의 최대 mip을 줄인다 |
| `r.textureStreaming.boost` | 1 | 요구 크기에 곱한다 |
| `r.textureStreaming.hidden_scale` | 0.5 | 숨은 것의 요구 |

풀의 크기를 장치 메모리에서 정하는 것은 TS3이다. 선택 mip은 `Package::OptionalPayload()`가 `Available`일 때만 `optionalMipsAvailable`을 켠다.

#### 5.7.6 머티리얼의 표본 배율(TS2c6)

UE는 머티리얼을 GPU로 그려 배율을 잰다(에디터의 레벨 빌드). Rocks는 번역이 만든 IR에서 구한다. 쿠킹할 때 장치가 없어도 되고 결과가 늘 같다.
- 텍스처를 표본하는 값의 좌표 식을 거슬러 올라간다. `UV 채널 × 상수 + 무엇이든`이면 배율은 상수다. 곱하기, 더하기, 성분 고르기와 묶기, 상수 회전 행렬만 따라간다.
- 두 축의 배율이 다르면 작은 쪽을 쓴다. 필요한 크기는 밀도를 배율로 나눈 값이므로 작은 쪽이 더 높은 해상도를 요구한다.
- 같은 텍스처를 여러 번 표본하면 표본마다 항목을 둔다. 쓰는 쪽이 최댓값을 고른다.
- 파라미터로 곱한 배율은 기본값을 쓰지 않고 "모름"으로 둔다. 인스턴스가 바꿀 수 있기 때문이다. 모르는 표본은 UV 0의 밀도, 배율 1이다.
- 스크린 좌표나 world 좌표로 표본하면 `FullMips`다. 메시의 UV와 상관이 없다.

#### 5.7.7 시험

- **`TextureStreamer`**: 기록 장치와 메모리 소스를 쓴다. 가까워지면 올리고 멀어지면 내림, 계산 중의 더하기와 빼기, 전송 중 `Remove`, staging 부족 뒤 이어서 시작, 실패한 mip을 다시 요구하지 않음, worker 수 0과 6의 결과가 같음, `Shutdown` 순서.
- **캐시**: 꼬리만 올림, `Full` 사용자가 먼저일 때와 나중일 때, `Full` 사용자가 떠난 뒤, 소스를 열 수 없는 텍스처, 새 판의 상주 mip 수, streamer 없는 캐시가 전과 같음.
- **장면**: 섹션이 텍스처를 나눠 쓰는 컴포넌트, 이동, 머티리얼 교체, 재지 않는 사용자와 함께 쓰는 텍스처, 직교 view.
- **쿠킹**: UV 밀도의 기준값(UE 식을 손으로 푼 값), 덮어쓴 슬롯, UV 없는 채널. 표본 배율의 식마다 하나씩.
