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
- 렌더 lane이 논리 handle이 가리키는 장치 텍스처를 통째로 바꾼다(`RenderHandleTable::ExchangeTexture`, 5.6절). 상주 mip 수는 장치 텍스처의 mip 수로 알고(`Device::GetTextureSubresources`), 논리 크기는 텍스처 메타에서 온다. 계획 9.5절이 말하는 값들을 묶은 구조체는 따로 없다.
- 프레임 packet과 재질·파라미터 묶음은 논리 handle(`RenderHandle`)만 든다. 그래프를 구성할 때 그 프레임의 snapshot으로 물리 텍스처를 찾아 import한다(RenderBase 7.4절).
- 게시 전에 구성된 그래프는 구 텍스처의 lease를 이미 잡고 있으므로, `Retire`가 그 그래프를 깨지 않는다.

**descriptor.**
- descriptor를 제자리에서 덮어쓰지 않는다. 프레임 slot이 2–3개라 이전 프레임이 아직 GPU에서 읽고 있기 때문이다.
- 비-bindless 바인딩(지금 규약)은 기록 때 snapshot의 물리 텍스처로 descriptor table·set을 만든다. 그래서 교체가 따로 필요 없다.
- 후속 bindless에서는 게시마다 새 descriptor index를 쓰고 옛 index는 GX7 fence 뒤에 회수한다. UE D3D12도 GPU가 쓰는 heap을 바꾸지 않는다.

**크기·mip 질의.**
- 셰이더의 텍스처 크기 질의와 재질의 텍스처 크기 입력은 논리 크기를 쓴다. 논리 크기는 텍스처마다 바뀌지 않는 값이라 파라미터 묶음의 상수로 둔다. 교체 때 상수 블록을 다시 쓰지 않는다.
- 노드가 정한 mip은 셰이더 helper가 장치의 mip으로 바꾼다. 바꿀 수 없는 읽기(gather, Custom HLSL의 `Load` 등)를 쓰는 텍스처는 "전체 상주 전용"이다. 식과 규칙은 [5.8.1절](05b-ShadersAndVisibility.ko.md)이 정한다. UE는 바꾸지 않는다.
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
- 회수는 업로드 fence 완료 뒤다. 업로드에 쓰지 않은 staging(읽기 실패, 취소)은 놓는 즉시 돌아온다. 회수를 부를 다음 제출이 없을 수 있기 때문이다. 크기 상한은 4.5절 IO·decode staging 예산이다.
- IO 우선순위는 둘이다(`RenderStreamPriority`). 고정 전송과 급한 올림은 `Normal`, 나머지는 `Low`다. 급한 올림은 상주 mip이 min(예산을 나눈 mip, 보이는 mip)보다 적고, 강제 전체 상주·지형·먼저 읽는 그룹이거나 그 차이가 2 mip("저해상도로 보임"이면 1 mip)을 넘는 것이다(5.8.2절). UE(`ES/StreamingTexture.cpp:600–609`)와 다른 점은 둘이다. UE는 목표가 보이는 크기를 넘으면 급하지 않은 것으로 본다. 많이 모자란지는 `r.Streaming.LowResHandlingMode`를 켰을 때만 보고 기본은 끔이다. 텍스처는 `Normal` 위로 올리지 않는다. 늦은 텍스처는 잠깐 흐릴 뿐이지만, 같은 IO를 쓰는 소리의 읽기가 늦으면 소리가 끊긴다. 올림을 시작하는 순서는 로드 우선순위(4.7절)다. 비동기 파일 읽기는 Core `Platform/AsyncFile.h`와 `Task/AsyncIoEvent.h`를 쓴다(중복 구현 금지). 덩어리가 패키지 안인지 별도 파일인지는 AssetSystem A1이 정한다.
- IO·hash 실패는 그 전송을 오류로 끝낸다. 그 텍스처는 현재 상주 상태를 유지하고 실패 상한(4.7절)에 기록한다. 상주 꼬리 실패는 4.6절 fallback이다.
- 선택 mip을 못 쓰는 경우는 둘로 나눈다(AssetSystem 21.1절 5).
  - 가용 상태가 Available이 아니면(파일이 없는 Absent, 크기가 다른 Corrupt) 선택 mip이 없는 텍스처로 등록한다. 4.3절 규칙으로 `maxMips`가 N − O가 되므로 열지 않고, 실패로도 세지 않는다. Corrupt의 Error 로그는 패키지를 로드할 때 로더가 남긴다.
  - Available인데 열거나 읽지 못하면 다른 mip의 실패와 같다: 실패 상한(4.7절)에 기록하고 목표 mip 수를 적은 Warning을 남긴다. 로드한 뒤에 파일이 사라진 `NotFound`도 여기에 든다. 필수 mip은 그대로 쓴다.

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
| TS2d | 셰이더의 절대 mip 변환과 "전체 상주 전용" 표시(TS2d1), 보이는지의 판단(TS2d2), 기본값 켬(TS2d3). [5.8절](05b-ShadersAndVisibility.ko.md) |
| TS2e | 화면 시험(mip별 색 텍스처의 올림·내림 픽셀 대조)과 측정 |

**`CopyTextureMips`.** `CopyTextureMips(대상, 대상 첫 mip, 원본, 원본 첫 mip, mip 수)`는 mip 구간을 모든 slice·깊이 면과 함께 복사한다.
- 프레임 기록이 아니라 업로드 기록에 쌓는다. `UploadTextureFromStaging`과 같은 목록이라 부른 순서대로 실행되고, 다음 제출보다 앞선다. 그래서 프레임 밖(렌더 lane의 자원 작업)에서 부를 수 있고, 상태는 업로드처럼 제출한 상태에서 바꿨다가 되돌린다.
- 두 텍스처는 차원·형식·slice 수가 같고, 짝이 되는 mip의 크기가 같아야 한다. view, MSAA, 여러 plane, 렌더 타깃과 깊이 타깃은 받지 않는다. 같은 텍스처끼리의 복사도 받지 않는다.
- 색과 블록 압축 형식만 받는다. 깊이 형식의 텍스처는 스트리밍하지 않는다.
- OpenGL ES는 3.2의 `glCopyImageSubData`를 mip마다 부른다. 압축 형식도 된다.

**내용을 나중에 채우는 텍스처(`TextureDesc::deferredContents`).** 지금의 `CreateTexture`는 Sampled 텍스처에 초기 픽셀 전체를 요구한다. 전송은 공유 mip을 GPU에서 복사하므로 그 픽셀이 CPU에 없다.
- 이 칸이 참이면 초기 픽셀 없이 만든다. 픽셀을 함께 주면 `InvalidArgument`다. 렌더 타깃·깊이·Storage·`CopyDestination` 텍스처는 원래 초기 픽셀이 없으므로 이 칸의 영향을 받지 않는다.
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
- **staging이 모자람.** `Begin`이 `CapacityExceeded`이고 아무것도 시작하지 않는다. 다음 프레임에 다시 부른다. 예산 전체보다 큰 요청은 쓰고 있는 staging이 하나도 없을 때 혼자 시작한다. 그래서 예산보다 큰 mip도 결국 올라온다. 그 staging은 돌려받는 대로 없앤다. mip이 둘 이상인데 합이 예산보다 크면 `InvalidArgument`다. 부른 쪽이 나눠서 올린다. 모자랐던 다음 `Update`는 넘긴 전송이 없어도 `SubmitUploads`를 부른다. 끝난 업로드의 staging을 거둘 다른 lane 작업이 없을 수 있기 때문이다(Inline 모드, 프레임 없음). 이 표시는 그 작업을 실제로 낼 때까지 남는다. 뒤의 다른 실패가 지우지 않는다.
- **블록 압축의 크기.** BC 텍스처의 가장 큰 mip은 폭과 높이가 블록 크기의 배수여야 한다(D3D의 규칙이다 — `PixelFormatInfo::topLevelBlockAligned`). 아니면 `Begin`이 `InvalidArgument`다. 정사각 2의 거듭제곱 텍스처는 4×4까지 줄일 수 있다. ASTC와 ETC2에는 이 규칙이 없다. ASTC 6×6은 2의 거듭제곱 크기가 6의 배수가 아니어도 된다. `MipTransferQueue::CanReside(전체 desc, mip 수)`로 미리 물을 수 있다.
- **취소.** 읽는 중이면 읽기가 끝난 뒤에, 넘길 차례면 다음 `Update`에서 끝난다. lane 작업은 시작할 때 취소 표시를 한 번 본다. 그 뒤의 취소는 성공으로 끝난다(5.2절의 부분 성공). 취소한 전송은 장치 텍스처를 만들지 않는다.
- **lease.** 옛 텍스처의 lease가 남아 있으면 장치 텍스처를 만들지 않고 "넘길 차례"로 되돌린다. 다음 `Update`가 다시 낸다. lane에서 바로 다시 내면 lease가 풀릴 때까지 lane이 헛돈다.
- **업로드의 제출.** lane 작업은 복사를 업로드 기록에 쌓기만 한다. 넘긴 전송이 하나라도 있으면 `Update`가 끝에 `RenderLane::SubmitUploads`를 한 번 부른다(RenderBase 5.6절). 그리는 프레임이 제출해 주기를 기다리지 않는다. 창을 최소화하면 프레임이 없어서, 제출하지 않은 기록이 staging과 바꾼 옛 텍스처를 계속 붙잡기 때문이다. 메모리가 모자라 제출 작업을 내지 못하면 다음 `Update`가 다시 낸다.
- **메모리 부족.** 결과의 `canRetry`가 참이면 그 mip의 실패가 아니라 잠깐 메모리가 모자란 것이다. 읽기, lane에 넘기기, 새 텍스처를 만든 뒤의 기록에서 난 `OutOfMemory`가 그렇다. 장치가 새 텍스처를 만들지 못한 `OutOfMemory`는 거짓이다. 비디오 메모리가 모자란 것이라 바로 다시 해도 같다.
- **게시하지 못한 전송.** 텍스처가 회수되었거나 장치가 실패하면 만든 텍스처를 놓고 오류를 준다. 회수는 늘 `StaleHandle`이다. `NotFound`는 소스에 그 mip이 없다는 뜻으로만 쓴다(5.4절의 선택 mip). handle은 옛 텍스처를 그대로 가리키고, 결과의 상주 수는 시작할 때의 값이다.
- **세대.** 큐는 asset revision을 모른다. 판이 바뀌면 캐시가 새 handle을 만들므로, 옛 handle의 전송이 새 판의 텍스처를 바꿀 수 없다. 옛 handle은 회수되고 그 전송은 오류로 끝난다.
- **끝내기.** `CancelAll`, `WaitForReads`, `Update`, lane의 `Drain`, `Update`의 순서다. 결과를 받지 않은 전송이 남은 채 큐를 없애면 `Fatal`이다. IO가 staging에 쓰고 있을 수 있기 때문이다.

**장치 텍스처를 worker에서 만들지 않는 까닭.** UE는 장치가 지원하면 비동기로 만든다. `concurrentResourceCreation`인 장치에서는 여기서도 할 수 있지만, OpenGL ES는 할 수 없어 경로가 둘이 된다. 먼저 렌더 lane에서 만들고, TS2e에서 그 시간을 잰다. 한 프레임에 0.5 ms를 넘으면 worker로 옮긴다.

**장치 할당 크기(GX14).** TS3으로 옮긴다(5.10.1절). 예산을 강제하는 단계에서만 쓴다. TS2의 계획은 쿠킹 mip의 byte 합을 쓴다.

**읽을 수 없는 텍스처.** 스트리밍 mip이 sidecar가 아니라 패키지 안에 있으면(`OpenStreamedBulk`가 `Unsupported`) 전체를 상주시킨다. 저장하지 않은 편집 중의 텍스처와 메모리로 만든 텍스처가 그렇다.

### 5.7 TS2c 구현: World 연결

TS2c는 텍스처 캐시, 상주 계획, 전송 큐를 잇고 장면에서 사용 기록과 관찰 지점을 모은다. 일곱 단계로 나눈다.

| 단계 | 내용 |
|---|---|
| TS2c1 | 메시 쿠킹이 슬롯의 UV 밀도(`MeshUvDensity`)를 채운다. 전에는 칸만 있었다 |
| TS2c2 | `TextureStreamer`: 계획과 전송 큐를 갖고 프레임마다 진행한다. 계획에 고정 거리, 동점 키, 큰 전송 규칙을 더한다 |
| TS2c3 | `TextureRenderCache`가 상주 꼬리만 올리고 나머지는 전송으로 올린다. 전체가 필요한 사용자를 나눈다. 텍스처 쿠킹이 스트리밍 mip을 sidecar에 둔다 |
| TS2c4 | 장면의 사용 기록과 관찰 지점 |
| TS2c5 | CVar, 품질 등급, 선택 mip |
| TS2c6 | 머티리얼의 표본 배율(`MaterialArtifact::textureSamples`)을 번역이 채운다 |
| TS2c7 | 다시 그리기와 완료 판단: 에디터 뷰포트, 썸네일, 반사 캡처, 그림자 캐시 |

**켜는 때.** CVar `render.texture_streaming.enable`의 기본값은 TS2d3부터 참이다. 명시 LOD 표본이 상주한 mip으로 바꿔 읽게 된(TS2d1) 뒤라야 켤 수 있다. 꺼져 있으면 모든 텍스처의 목표가 전체 mip이고, 필수 mip이 다 올라올 때까지 `Uploading`이다. 선택 mip이 있으면 그 뒤에 올라와 한 단계 더 선명해진다. 머티리얼도 텍스처가 `Uploading`인 동안 기다린다(5.7.3절).

#### 5.7.1 슬롯의 UV 밀도(TS2c1)

밀도는 UV 1이 메시 공간에서 몇 cm인지다. 텍스처가 화면에서 필요로 하는 texel 수는 `밀도 × 화면 크기 ÷ 거리`다(4.2절).
- 식은 UE `FUVDensityAccumulator`와 같다. 삼각형마다 √(넓이 ÷ UV 넓이)를 구해 정렬하고, 양 끝 10%를 버린 뒤 √넓이로 가중 평균한다. 정렬하고 버리는 것은 LOD의 섹션마다 한다. 넓이나 UV 넓이가 거의 0인 삼각형은 세지 않는다.
- 슬롯 하나의 값은 그 슬롯을 쓰는 모든 LOD의 섹션을 합친 가중 평균이다. LOD의 가중치는 같다(UE와 같다). UE는 voxel로 모양을 지키는 Nanite 메시만 원본 메시로 재는데, 여기서는 늘 쿠킹한 LOD로 잰다. voxel로 바뀌는 것은 Polyte 데이터뿐이고 LOD는 삼각형 그대로다.
- `overrideDensities`가 참인 슬롯은 바꾸지 않는다. UV가 없는 채널은 0이다.
- 결과는 쿠킹한 메시의 `materialSlots[].uvDensity`에 쓴다. 저장한 에셋은 바꾸지 않는다. 정적 메시와 스킨 메시의 쿠킹 버전을 하나씩 올린다.
- Polyte의 섹션 밀도(`MeshPolyte::uvDensities`)는 그대로 둔다. 변위의 mip만 정하므로 넓이의 비로 충분하고, 바꾸면 화면이 달라진다.

#### 5.7.2 `TextureStreamer`(TS2c2)

WorldIntegration의 클래스다. `ResidencyPlanner`와 `MipTransferQueue`를 하나씩 갖는다. 렌더 lane 하나에 하나다. 모든 함수는 게임 lane에서 부른다.

```cpp
TextureStreamer streamer(allocator, scheduler, lane, device, mipProvider);
auto id = streamer.Add({.asset = asset, .handle = handle, .fullDesc = desc,
                        .plan = planned, .residentMips = tail});
auto user = streamer.AddUser(world, {.bounds = bounds, .margin = margin}, uses);  // 컴포넌트 하나
streamer.MoveUser(user.Value(), {.bounds = newBounds, .margin = margin});
streamer.Tick({.viewpoints = viewpoints});                   // 프레임마다 한 번
streamer.Remove(id.Value());                                 // handle을 Retire하기 전에
```

**등록과 사용 기록은 따로다.** 텍스처의 등록은 장치 텍스처가 준비된 뒤에 온다. 사용 기록은 프리미티브를 보낼 때 온다. 보통 기록이 먼저다. 그래서 기록은 등록 번호가 아니라 `AssetId`를 가리킨다.
- 등록되지 않은 텍스처의 기록은 표에 남아 있다가 등록할 때 계획에 들어간다.
- 등록을 지워도 기록은 남는다. 다시 등록하거나 새 판으로 바꾸면 그대로 이어진다.
- 기록은 컴포넌트마다 묶는다(`AddUser`). 묶음 하나가 World의 번호, 자리 하나(`TextureUserPlace` — world bounds와, 표면이 그 밖으로 나갈 수 있는 여유), 쓰임의 목록을 갖는다. 쓰임은 `(AssetId, 계수, 종류)`다(종류는 5.8.2절). 움직이면 자리만 바꾼다(`MoveUser`).

**목표를 정하는 두 방법.** 등록마다 하나를 고른다.

| 방법 | 언제 | 목표 |
|---|---|---|
| 계획 | `Streamed` 사용자만 있고 스트리밍이 켜짐 | `ResidencyPlanner`가 정한다 |
| 고정 | `Full` 사용자가 있음, 스트리밍이 꺼짐, 새 판을 채우는 중 | `SetFixedMips`로 준 mip 수다. 계획에는 등록하지 않는다. 크기는 고정분으로 따로 세어 풀에서 빼고, 고정이 풀리면 바로 예산에 돌아온다(4.10절) |

- 두 방법은 같은 handle의 전송을 쓴다. 방법이 바뀌어도 handle과 기록은 그대로다.
- 고정으로 바꾸면 지금 상주 mip에서 목표까지 올린다. 이미 더 많이 상주하면 그대로 둔다. 계획으로 돌아가면 지금 상주한 채로 계획에 등록하고, 내리는 것은 계획이 정한다.
- 고정 전송은 계획의 전송보다 먼저 시작한다. 새 텍스처가 자리를 바꿀 때까지 옛 텍스처가 함께 있으므로, 잠깐 더 쓰는 메모리는 옛 텍스처의 크기다. 진행 중인 고정 전송의 그 합은 `temporaryBytes`까지다. 하나도 없을 때는 더 큰 것도 하나 시작한다. 그래서 스트리밍을 끌 때도 한꺼번에 메모리가 두 배가 되지 않는다. 꼬리만 있는 텍스처는 옛 텍스처가 작으므로 레벨을 읽을 때는 이 상한에 걸리지 않고, staging 예산만 따른다.
- 새 mip들이 staging 예산보다 크면 들어가는 만큼만 나눠 올린다. mip 하나가 예산보다 크면 다른 staging이 없을 때 혼자 올린다. 계획의 올림도 같다.

**프레임 하나의 순서.** `Tick`은 이렇게 한다.
1. 계산 작업을 거둘 프레임이면 끝나기를 기다린다. 아니면 계획을 만지지 않는다.
2. 전송 큐의 `Update`로 끝난 전송을 받는다. 등록에 적은 전송 번호와 다른 결과는 버린다(지운 등록이나 바뀐 판의 것이다).
3. 계산을 거뒀으면 취소와 내림을 처리한다. 내림이 메모리를 먼저 돌려준다.
4. 고정 목표에 못 미친 등록의 전송을 시작한다.
5. 계산을 거뒀으면 올림을 처리한다. 4번이 staging이나 메모리가 모자라 멈췄으면 이번에는 하지 않는다. 작은 올림이 staging을 계속 나눠 가지면 큰 고정 전송이 끝내 시작하지 못하기 때문이다.
6. 도는 계산이 없으면, 기다리는 사용자(5.7.4절 `IsUserSettled`)와 처음 올라오는 텍스처(5.7.7절)를 새 결정과 견준다. 이어서 모아 둔 변경(등록, 상주 mip 수, 실패, 기록)을 계획에 넣고 새 계산을 시작한다. 앞 계산이 새 요청을 내지 않았고 그 뒤로 바뀐 것이 없으면 계산하지 않는다. 다시 해도 같은 결과다. 화면을 벗어난 지 얼마 되지 않은 물체나 곧 돌아올 예산(`growingBudgetBytes`, 4.10절)이 있으면 프레임이 지나는 것만으로 결과가 바뀌므로 쉬지 않는다(5.8.2절).

3번과 5번은 그 사이 지웠거나, 고정 목표가 되었거나, 상주 mip 수가 바뀐 텍스처의 요청을 버린다. 계획에 등록된 텍스처가 하나도 없으면(스트리밍이 꺼져 있을 때) 6번은 계산하지 않는다.

**계산은 작업 하나다.** `Begin`과 `Advance` 전부를 worker 작업 하나로 내어 `frames_per_update`번째 `Tick`에서 거둔다.
- `Begin`도 worker가 한다. 바뀐 기록을 옮기는 일이라 기록이 많으면 게임 lane에서 하기에 무겁다. 관찰 지점은 작업이 끝날 때까지 따로 복사해 둔다. 그래서 streamer의 allocator는 여러 스레드의 할당과 해제를 지원해야 한다.
- 거두는 프레임이 정해져 있으므로 작업의 빠르기에 따라 결과가 달라지지 않는다. 그때까지 끝나지 않았으면 부른 스레드가 기다린다.
- 기록 10만 개마다 한 프레임 늦게 거둔다. 기록 100만 개의 계산은 worker 하나에서 70–110 ms라(4.10절), 다섯 프레임(초당 60프레임에서 83 ms) 뒤에 거두면 게임 lane이 기다린다. 걸린 시간이 아니라 기록 수로 늦추므로 결과는 그대로 정해져 있다. 요구는 그만큼(100만 개면 열 프레임) 늦게 바뀐다.
- 프레임마다 조각을 내고 다음 프레임에 기다리면, 가장 긴 마지막 조각(4.10절 표)을 게임 lane이 기다린다.
- worker가 없거나 작업을 내지 못했으면 거두는 `Tick`에서 바로 계산한다. 거둘 때까지 worker가 작업을 꺼내지 않았으면 도로 가져와 바로 계산한다. 결과와 거두는 때는 어느 쪽이든 같다.
- 모아 둔 변경을 계획에 넣는 일(6번)은 프레임마다 나누지 않는다. 기록이 수십만 개인 장면에서 실행 중에 켜면 그 프레임 하나가 길어진다. 레벨을 읽는 동안은 묶음이 조금씩 오므로 문제가 없다.

**`Remove`.** 그 텍스처의 전송을 취소하고 바로 돌아온다. handle은 부른 쪽이 이어서 회수해도 된다. 진행 중인 전송은 `StaleHandle`이나 `Cancelled`로 끝나고 결과는 버린다.

**mip을 읽는 소스.** 등록할 때 열지 않고 전송을 시작할 때 `TextureMipProvider::OpenMips(텍스처, 첫 mip, mip 수)`로 연다. 텍스처 캐시가 구현한다(`OpenStreamedBulk`). 전송이 끝나면 큐가 놓는다. 등록할 때 모두 열면 열린 파일이 텍스처 수만큼 남고, 여는 비용도 레벨을 읽는 동안 몰린다.

**staging이 모자랄 때.** 올림이 `CapacityExceeded`면 거기서 멈추고 남은 요청은 버린다. 다음 계산이 다시 낸다. 요청을 이어서 처리하지 않는 까닭은 그 사이 새 계산이 목록을 바꾸기 때문이다. 고정 전송은 목표가 남아 있으므로 다음 `Tick`이 다시 시도한다. 소스를 열다 메모리가 모자란 것(`OutOfMemory`)도 같다. 실패로 적지 않는다.

**전송 도중에 메모리가 모자랄 때.** 결과의 `canRetry`가 참이면(5.6절) 실패로 적지 않고 30 `Tick`을 쉰 뒤 다시 올린다. 바로 다시 하면 메모리가 돌아올 때까지 프레임마다 같은 mip을 파일에서 읽는다. 쉬는 동안에는 고정 전송도 계획의 올림도 시작하지 않는다. 내림은 메모리를 돌려주므로 그대로 한다. Error는 한 번만 남기고, 전송이 하나라도 성공하면 다시 남길 수 있다. 장치가 새 텍스처를 만들지 못한 것은 전처럼 그 mip의 실패다.

**진행 중인 전송의 표시.** 요청을 시작하면 계획에 목표를 적는다(`SetResidency(상주, 목표)`). 시작하지 못한 요청은 적지 않는다.

**남을 mip 수(`KeptMips`).** 지금 상주하고 진행 중인 전송이 끝난 뒤에도 남을 mip 수다. 내리는 중이면 그 목표이고, 아니면 `ResidentMips`와 같다. "모두 올라왔다"는 이것으로 판단한다. `ResidentMips`로 판단하면 곧 내려갈 텍스처를 다 올라온 것으로 보고, 새로 온 `Full` 사용자가 `Ready`를 받았다가 잃는다.

**다 올라왔는지(`IsSettled`).** 다음이 모두 참이면 참이다: 진행 중인 전송과 넣지 않은 변경이 없다, 고정 목표에 못 미친 등록이 없다(실패한 것은 뺀다), 마지막 변경과 마지막 관찰 지점 뒤에 시작한 계산이 끝났고 그 계산이 낸 요청과 미룬 요청이 없다, 곧 숨은 것으로 바뀔 물체와 곧 돌아올 예산이 없다(5.8.2절). 화면 시험과 썸네일이 이것을 기다린다. 움직이는 물체나 카메라가 있으면 프레임마다 변경이 생겨 끝내 참이 되지 않을 수 있다. 기다리는 쪽은 장면을 멈추거나 상한을 둔다.

**크기를 재지 않는 사용자.** `AddUnmeasuredUser(AssetId)`로 센다. 하나라도 있으면 그 텍스처는 관찰 지점과 상관없이 모든 mip을 요구한다(desc의 `usedAnywhere`). 자리를 모르므로 늘 보이는 것으로 친다. 컴포넌트의 묶음에서 크기를 잴 수 없는 텍스처는 자리를 알므로 기록 종류 `FullMips`로 넣는다. 묶음의 항목은 종류(`TextureUseKind`: `Ignored`, `Measured`, `FullMips`)를 갖는다. `Ignored`는 계획의 `Unsized`가 된다. 셋의 차이는 5.8.2절에 있다.

**끝내기.** `Shutdown`은 먼저 계산 작업을 기다리고, 그다음 5.6절의 순서(`CancelAll` → `WaitForReads` → `Update` → lane `Drain` → `Update`)로 끝낸다. 텍스처 캐시의 `Shutdown`이 handle을 회수하기 전에 부른다. 전송이 모두 끝나면 열린 소스가 없으므로 `AssetManager`를 없앨 수 있다.

**계획에 더하는 것.**
- `StreamingViewpoint::fixedDistance`: 0보다 크면 bounds까지의 거리 대신 쓴다. 직교 view가 쓴다(5.7.4절).
- `StreamingTextureDesc::tieBreaker`: 우선순위가 같을 때의 순서다. 지금은 등록한 자리 번호인데, 등록은 IO가 끝난 순서라 실행마다 다르다. `AssetId`에서 만든 값을 넣는다. 같으면 자리 번호를 쓴다.
- 임시 상한보다 큰 전송: 큰 올림은 진행 중인 올림과 자리를 못 얻은 내림이 없을 때, 큰 내림은 진행 중인 전송이 하나도 없을 때 하나만 시작한다(4.5절). UE는 그런 텍스처의 최대 mip을 낮춰서 8K 텍스처가 조용히 흐려진다. 여기서는 낮추지 않는다. `MipLimitReason::TemporaryLimit`과, 임시 상한이 꼬리보다 작을 때의 `CapacityExceeded`는 없앤다.

#### 5.7.3 텍스처 캐시(TS2c3)

**쿠킹한 mip의 자리.** 텍스처 쿠킹은 스트리밍 mip을 패키지 안(`Package`)에 두었다. 패키지 안의 bulk는 패키지와 함께 메모리에 올라오므로 스트리밍할 수 없다. TS2c3에서 스트리밍 mip을 sidecar(`Sidecar`)로 옮긴다. 상주 꼬리와 비스트리밍 텍스처는 패키지 안에 그대로 있다.
- 처리기 버전을 5에서 6으로 올린다. 너겟의 값은 그대로라 다시 압축하지 않는다.
- sidecar를 만들지 않는 쿠킹(서버)과 저장하지 않은 편집 중의 텍스처는 전처럼 패키지 안이다. 이런 텍스처는 전체를 한 번에 올리고 스트리밍하지 않는다.
- sidecar의 mip은 `Package::BulkBytes`로 읽을 수 없다. 그리는 텍스처의 mip은 전송이 읽는다. CPU에서 모든 mip을 읽는 도구와 시험은 `VisitTexturePlatformData`를 쓴다. sidecar의 mip을 미리 읽어 두고(`StreamedBulk::ReadBlocking`), 부른 스레드를 그동안 막는다. Ignis의 `BakeTextureInput.cpp`는 에디터가 연 패키지를 읽으므로 sidecar가 없다. 쿠킹 패키지를 받으면 `BulkBytes`의 `Unsupported`로 끝난다.
- 선택 mip의 사본(`DuplicateNonOptionalMips`)은 계속 만들지 않는다. UE는 한 파일을 이어 읽으려고 사본을 둔다. 여기서는 mip마다 따로 읽으므로 이득이 없다.

**사용자의 두 종류.** GPU 텍스처의 크기나 mip 수를 값으로 적어 두는 쪽과, 지금 있는 mip으로 표본하면 되는 쪽이 있다. 앞의 것은 상주 mip이 바뀌면 틀린 값을 쥐게 된다. 그래서 `Acquire`, `Release`, `Find`가 사용자의 종류를 받는다.

| `TextureUserKind` | 쓰는 곳 | 뜻 |
|---|---|---|
| `Full`(기본) | 한 번 그려 두고 쓰는 머티리얼의 텍스처(지형 grass map, 머티리얼로 render target 그리기), UI, 광원과 IES, 라이트맵, 머티리얼의 profile 텍스처, 후처리의 LUT와 kernel, sky와 반사 cubemap, 도구 화면, 시험 | 모든 mip이 상주할 때까지 `Uploading`이고, 그 뒤로 내리지 않는다 |
| `Streamed` | 머티리얼과 런타임 머티리얼의 텍스처 테이블 | 꼬리가 준비되면 `Ready`다. 상주 mip이 프레임 사이에 바뀔 수 있다 |

- 기본이 `Full`이므로, 이 규칙을 모르는 코드는 지금과 같은 텍스처를 받는다. 렌더 자원 인터페이스(`RenderSceneResources::AcquireTexture`, `ReleaseTexture`, `FindTexture`)도 종류를 받는다.
- 머티리얼은 텍스처가 `Uploading`인 동안 준비된 것으로 보지 않는다(`TexturesSettled`, `ProfileTexturesSettled`, 런타임 머티리얼의 같은 판단). `Loading`만 기다리면 꺼져 있을 때도 꼬리로 그렸다가 선명해지고, profile 텍스처는 꼬리의 크기와 mip 수를 값으로 적은 채 다시 고쳐지지 않는다.
- 텍스처를 만들 때는 늘 꼬리만 올린다. sidecar의 mip은 비동기로만 읽을 수 있기 때문이다. `Full` 사용자가 있으면 고정 목표를 전체로 두고 전송으로 마저 올린다.
- `Full` 사용자가 나중에 생겨도 같다. handle이 바뀌지 않으므로 이미 그리던 `Streamed` 사용자는 아무것도 다시 만들지 않는다.
- `Full` 사용자가 모두 떠나면 고정 목표를 푼다.
- 한 번 그린 결과를 두고 쓰는 쪽은 그리기 전에 `RenderSceneConnection::RequireLatestMaterial`로 묻는다. 이 함수가 머티리얼의 텍스처를 `Full`로 잡고, 다 올라올 때까지 `NotReady`를 준다. 잡는 것과 묻는 것을 두 함수로 나누면 잡지 않고 묻는 쪽이 끝없이 기다린다. 큰 mip을 읽지 못한 텍스처는 부르는 쪽이 고른다(`MissingMips`). 저장되는 grass map은 실패로 끝내고, render target 그리기는 있는 mip으로 그린다.
- 고정 목표까지 올리지 못하면 `Find(Full)`은 `Failed`이고 `Streamed`는 지금 mip으로 계속 그린다. Warning을 한 번 남긴다. 회복하는 길은 둘이다. 에셋이 다시 저장되면(어느 에셋이든) 다른 실패한 텍스처와 같이 새 판을 만든다. 새 판은 handle이 새것이고, `PublishNext`가 옮긴 수에 든다. 같은 등록이 다시 올라오기도 한다(스트리밍을 껐다 켬, `ClearFailures`, 새 `Full` 사용자). 이때는 handle이 그대로라 handle만 보는 쪽이 회복을 알 수 없으므로, 모두 올라오면 `PublishNext`가 id만 알리고 옮긴 수에는 넣지 않는다. UI brush와 노드 그림처럼 캐시를 직접 묻는 쪽은 handle, 상태, `baseMip`을 함께 견준다. 읽지 못했던 선택 mip이 뒤에 올라오면 `baseMip`만 바뀐다. 실패를 보고 텍스처를 놓으면 회복한 것을 알 수 없다. 그래서 라이트맵과 노드 그림은 실패한 텍스처도 쥔 채 상태를 계속 본다.
- 스트리밍이 꺼져 있으면 `Streamed` 사용자도 필수 mip이 다 상주할 때까지 `Uploading`을 받는다. 선택 mip은 기다리지 않는다. `Full` 사용자는 선택 mip까지 기다린다. 한 번 `Ready`를 준 텍스처는 다시 `Uploading`으로 돌아가지 않는다. 켰다가 끈 것은 `TextureStreamer::EnabledChanges`로 안다. 등록할 때의 값과 다르면 그 사이에 켜져 있던 때가 있고, 그때 꼬리로 이미 보였다. 프레임마다 켜져 있는지를 견주면, 같은 프레임에 켰다 끈 것을 놓친다.

**올리는 mip.** 꼬리는 쿠킹이 정한 `residentTailMips`다. 블록 압축 텍스처의 꼬리는 쿠킹이 이미 블록 규칙에 맞춘다(AssetSystem 12.5.1절 7 SC1). 꼬리부터 전체까지 어느 단계든 장치가 만들 수 없으면 등록할 때 `InvalidArgument`로 거른다. 스트리밍 mip이 sidecar에 있는데 꼬리가 0인 데이터는 손상(`CorruptData`)이다.
- 등록하기 전에 읽지 않은 mip까지 메타를 검사한다. 크기가 mip 사슬과 다르거나 바이트 수가 형식과 크기로 계산한 값과 다르면 `CorruptData`다(`MipExtent`, `MipByteSize`). 꼬리의 업로드 검사는 꼬리만 본다. 바이트 수와 파일의 구간이 똑같이 길면 읽기도 해시도 이상을 알지 못하고, 앞부분만 읽은 틀린 그림이 된다.
- mip 하나는 한 번에 읽는다. 읽기 하나의 상한(`StreamedBulkMaxReadBytes`, 4 GiB − 1)을 넘는 mip은 읽지 못하고 실패로 남는다. 16384×16384의 화소당 16바이트 형식이 그렇다.
- 등록은 `ResourceReady` 통지를 받은 뒤에 한다. 그 전에는 `ExchangeTexture`를 할 수 없다.
- 장치가 만들 수 있는 크기인지는 꼬리가 아니라 올릴 수 있는 가장 큰 mip으로 본다. 넘으면 처음부터 `DeviceLimit`로 실패한다.
- 등록이 실패하면 그 텍스처는 `Failed`다. 꼬리만으로 조용히 그리지 않는다.

**`TextureRenderInfo`.** `width`, `height`, `mips`는 논리 값이라 바뀌지 않는다. `baseMip`은 지금 상주한 가장 큰 mip이고, `Streamed` 텍스처에서는 프레임마다 다를 수 있다. 셰이더에 상수로 넘기지 않는다.

**새 판.** 다시 저장한 텍스처의 새 판(`next`)은 따로 등록하고, 고정 목표를 지금 화면에 있는 옛 판의 가장 큰 mip보다 작지 않은 mip까지로 둔다(가장 긴 변의 texel 수로 견준다. 새 판이 그보다 작으면 모든 mip이다). 거기까지 올라와야 바꿀 수 있다(`IsPublishable`). mip의 수로 견주면, mip이 하나뿐이던 텍스처나 render target을 mip이 있게 다시 저장했을 때 1×1만으로 바꾸게 된다. 채우는 동안 옛 판이 더 올라가면 목표도 올린다. 채우는 바이트는 다른 고정분처럼 풀에서 뺀다. 두 판이 실제로 함께 메모리에 있으므로, 풀이 꽉 찼으면 그동안 다른 텍스처가 내려갈 수 있다. 꼬리에서 바꾸면 저장할 때마다 흐려졌다 선명해진다. 바꿀 때 `AssetId`의 기록을 새 등록에 잇고 고정 목표를 사용자 종류에 맞게 다시 정한다. 옛 판의 등록은 바꾸는 순간 지운다. 그 뒤로 옛 판에 새 전송을 내지 않는다. 다만 이미 렌더 lane에서 돌던 전송은 끝까지 가므로, 옛 판의 mip 수가 한 번 더 바뀔 수 있다. 같은 handle의 내용만 바뀌므로 그리는 쪽은 영향이 없고, 놓을 때는 그 전송이 끝난 뒤에 놓는다. 새 판을 그만큼 올리지 못하면 새 판을 버리고 옛 판을 그대로 둔다.

**비스트리밍 텍스처의 크기.** 캐시가 전체 상주 텍스처의 바이트 합을 세어 streamer에 준다. 더하고 뺄 때만 바꾼다. 프레임마다 모두 세지 않는다. 바꾼 뒤 놓기를 기다리는 옛 판은 바꾸는 순간부터 세지 않는다. 몇 프레임 동안이고, 놓는 때를 예산으로 앞당길 수 없다. 세면 저장할 때마다 풀이 잠깐 줄어 다른 텍스처가 내려간다.

#### 5.7.4 사용 기록과 관찰 지점(TS2c4)

**묶음 하나는 컴포넌트다.** 한 컴포넌트의 여러 섹션이 같은 텍스처를 쓰면 계수의 최댓값으로 합친다. bounds는 컴포넌트의 world bounds다. 섹션마다 나누지 않는 것은 UE의 동적 컴포넌트와 같다.
- 계수 = max(슬롯 밀도[UV 채널] ÷ |표본 배율|) × 컴포넌트 scale의 절댓값 가운데 가장 큰 축이다. 배율을 구하지 못했거나 그 채널의 밀도가 없으면 재지 않은 것으로 세어 모든 mip을 요구한다(5.7.6절). UE는 UV 0의 밀도와 배율 1을 쓰고, 그것도 없으면 기록을 뺀다. 그러면 실제보다 적게 요구해 흐려질 수 있다.
- 컴포넌트 scale이 0이면 보이지 않으므로 가장 작은 계수(1e-6)다. 재지 않은 것이 아니다. 계수는 [1e-6, 1e12]로 자른다.
- 컴포넌트의 스트리밍 거리 배수(`streamingDistanceMultiplier`)를 곱한다. `ignoreInstanceForTextureStreaming`을 켠 컴포넌트는 종류를 `Ignored`로 적는다. 크기를 정하는 데는 넣지 않는다. 다른 기록이 있으면 그것만으로 정하고, 없으면 화면에 보이는 동안 모든 mip을 요구한다(5.8.2절). UE는 이런 텍스처를 unknown reference로 다룬다. 적지 않으면 아무도 쓰지 않는 텍스처로 보여 내려간다.
- 실행 중 만든 메시는 밀도를 재지 않는다. 그 텍스처는 모든 mip을 요구한다.
- 인스턴스 메시는 컴포넌트 하나가 묶음 하나다. 인스턴스 scale의 최댓값(`InstancedStaticMeshComponent::LargestInstanceScale`)을 곱한다.
- 스플라인 메시는 곡선이 가장 많이 늘어난 자리의 배율과 단면 scale(`startScale`, `endScale`) 가운데 큰 값도 곱한다(1보다 작으면 1, `SplineMeshCurve::LargestStretch`). 길게 늘인 도로는 UV 1이 더 긴 거리에 걸린다. 전체 길이의 비로 재면 한쪽만 늘어난 도로의 늘어난 쪽이 흐려진다.
- 인스턴스와 스플라인의 배율은 UE의 스트리밍 기록에 없다(컴포넌트 scale만 곱한다). 여기서는 넣는다. 빠지면 그 물체의 텍스처가 흐려진다.
- 묶음은 렌더러에 보내는 프리미티브에 만들고, 메시와 머티리얼을 놓을 때 지운다. 대신할 텍스처를 기다리는 새 모습은 보내기 전에 만든다(아래 "바꾸기 전에 기다린다"). 대신할 것을 기다리며 아직 그리는 옛 모습도 그때까지 센다. 머티리얼이나 메시가 바뀌면 목록을 다시 만든다. 움직이면 자리(bounds)만 바꾼다. 배율이 바뀌면 계수가 달라지므로 목록을 다시 만든다. 자리에는 머티리얼이 표면을 밀 수 있는 길이도 든다(5.8.2절).
- 인스턴스와 스킨 메시의 bounds는 알림 없이 바뀐다(인스턴스 이동, 자세). 이 둘은 프레임마다 bounds와 배율을 견주고, 다를 때만 적는다.
- 적는 일은 `Prepare`가 조명을 견주느라 프리미티브를 도는 김에 한다. 따로 돌지 않는다. 바뀐 것이 없는 프리미티브는 기록자를 부르지 않는다.
- 적지 못하면(메모리 부족) 다음 프레임에 다시 한다. 계속 실패해도 로그는 한 번만 남긴다.
- 머티리얼의 새 판으로 텍스처 테이블이 바뀌면 그 머티리얼을 쓰는 프리미티브의 목록을 다시 만든다.
- 런타임 머티리얼은 값이 바뀔 때 프리미티브를 다시 보내지 않는다. `RuntimeMaterialRenderCache`가 쓰는 텍스처가 바뀐 런타임 머티리얼을 표시해 두고(`HaveTexturesChanged`), 연결이 프레임마다 World들에 알리고, 모든 World가 적은 뒤에 지운다. 그 머티리얼을 쓰는 프리미티브의 목록을 다시 만든다. 보이는 텍스처만 넣는다. 읽는 중인 텍스처는 꼬리만 있으면 보이게 되고, 그때 목록을 다시 만든다.
- 꺼져 있을 때도 묶음은 만든다. 그래야 실행 중에 켤 때 다시 만들지 않아도 된다.

**바꾸기 전에 기다린다.** 그리던 물체의 머티리얼이나 LOD가 바뀌면 새 텍스처는 꼬리만 있을 수 있다. 바로 바꾸면 흐린 그림이 보였다가 선명해진다. 그래서 새 모습의 텍스처가 필요한 만큼 올라올 때까지 옛 모습을 그린다(`TextureUseRecorder::IsUserSettled(새 모습의 사용자, 옛 모습의 사용자)`).
- 기다리는 동안 새 모습도 사용자로 적는다. 그래야 계획이 올린다. 처음 나타나는 물체는 대신할 옛 모습이 없으므로 기다리지 않는다.
- 옛 모습도 쓰는 텍스처는 화면에 이미 있으므로 기다리지 않는다. 배율만 바뀌었거나 같은 텍스처를 쓰는 LOD는 바로 바뀐다.
- 필요한 mip 수는 계획이 예산까지 보고 정한 수(`budgetedMips`)다. 한 번 채운 텍스처는 다시 기다리지 않고, 기다리는 동안 요구가 줄면 줄어든 만큼만 기다린다. 카메라가 계속 다가와도 끝난다.
- 읽지 못한 텍스처, 계산이나 전송의 메모리가 모자란 때, 장치에 없는 텍스처, `Ignored`는 기다리지 않는다. 기록하지 못했을 때도 같다. 전송의 메모리는 마지막으로 모자란 뒤 30프레임 동안 모자란 것으로 본다. 그 전에 전송 하나가 끝나면 바로 풀린다.
- 스킨 메시의 LOD는 컴포넌트가 LOD를 바꾸기 전에 기다린다(미리 올린 메시와 머티리얼에 텍스처를 더한다). 바꾼 뒤에 기다리면 옛 LOD의 자세가 멈춘다. 머티리얼만 바뀐 스킨 메시는 정적 메시와 같다. 스킨 메시 에셋을 바꾼 것과 고정 LOD는 같은 까닭으로 기다리지 않고 바로 바뀐다. 새 텍스처가 올라오는 동안은 흐릴 수 있다.
- 120프레임이 지나면 텍스처가 올라오지 않아도 바꾼다. 프레임 수는 그리고 있는 옛 모습에 센다. 렌더 상태를 매 프레임 다시 만드는 물체도 옛 모습은 그대로라 이 상한에 걸린다. LOD를 되돌려 옛 모습으로 돌아가면 0부터 다시 센다.

**크기를 재지 않는 쓰임.** 데칼, 후처리, 광원 함수, Plume, UI 머티리얼이 그렇다. 이런 사용자가 있는 머티리얼의 텍스처를 메시의 기록만으로 정하면, 멀리 있는 메시와 가까운 데칼이 함께 쓰는 텍스처가 흐려진다.
- 머티리얼의 사용자도 종류(`MaterialUserKind`: 잰다, 재지 않는다)를 갖는다. 캐시(`MaterialRenderCache`, `RuntimeMaterialRenderCache`, `RenderSceneResources`)의 `Acquire`와 `Release`, `RenderSceneConnection`의 `UseMaterial`과 `UnuseMaterial`이 받는다. 기본은 "재지 않는다"다. 재는 쪽은 메시 프리미티브(LOD 미리 읽기, 스킨 Polyte, 인스턴스 LOD 목록 포함), 지형 component(5.10.6절), 엔진 기본 머티리얼이다.
- 연결은 머티리얼을 늘 "잰다"로 한 번 잡는다. 재지 않는 사용자가 하나라도 있는 동안에만 "재지 않는다"로 하나 더 잡는다. 두 번째 것은 상주 목표만 바꾸므로 렌더러의 제거를 기다리지 않고 바로 놓는다. 그래서 놓기를 기다리는 목록은 종류를 몰라도 된다.
- 런타임 머티리얼도 부모를 같은 방식으로 잡는다. 부모를 기본값으로 잡으면 런타임 머티리얼 하나가 부모의 텍스처를 모두 전체 상주로 만든다. 자기가 바꾼 텍스처는 스스로 센다.
- 장면을 거치지 않고 캐시를 바로 쓰는 쪽(머티리얼 미리보기, UI)도 이 기본값으로 안전하다.
- 재지 않는 사용자가 하나라도 있는 머티리얼은 텍스처마다 `AddUnmeasuredUser`를 부른다. 놓기를 기다리는 옛 판도 놓을 때까지 센다. 세다가 메모리가 모자라면 되돌리고 다음 `Update`에서 다시 한다.
- 기록이 없는 쓰임은 머티리얼을 바꿀 때 새 텍스처를 기다리지 않는다. 처음에는 작은 mip으로 보이고, 모든 mip을 요구하므로 곧 선명해진다.
- 데칼의 기록은 그쪽 단계에서 더한다.

**관찰 지점.** 등록된 모든 view에서 만든다(`TextureViewpointOf`). 모은 것은 `RenderSceneConnection::TextureViewpoints()`가 주고, 호스트가 텍스처 캐시의 `Update`에 넘긴다. 다음 계산이 쓴다.
- 다시 그리지 않은 view(Realtime을 끈 에디터 뷰포트)는 마지막 관찰 지점을 그대로 쓴다. view의 등록이 풀릴 때 지운다. LOD 선택의 `KeepUndrawnViews`와 같은 까닭이다. 이렇게 하지 않으면 한 번 그린 뒤 관찰 지점이 사라져 텍스처가 내려간다.
- `sampleWidth` = 출력 폭이다. temporal 경로는 mip bias로 출력 해상도 기준 표본을 고른다. mip bias에 더하는 −0.3은 세지 않는다(UE와 같다). 출력보다 크게 그리는 view는 렌더 폭이다. 이때 렌더러는 mip을 렌더 해상도에 맞춰 고른다. `outputSize`가 0이면 렌더 폭이다. Native와 Spatial 경로는 렌더 폭이다(4.1절). 이어서 갱신하지 않는 view와 조명이 없는 보기 모드도 렌더 폭이다. 렌더러가 그런 view에서는 temporal 누적을 끄기 때문이다. 판정 함수(`UsesTemporalUpsampling`, `HasSceneLighting`)는 렌더러와 함께 쓰도록 RenderData에 둔다.
- `boost` = 1 ÷ min(tan(`ViewDesc::horizontalFov` ÷ 2), 1) × `render.texture_streaming.boost`다(4.1절). `lodDistanceFactor`는 쓰지 않는다. 화각이 0 이하이거나 유한하지 않은 view는 관찰 지점을 만들지 않는다.
- 직교 view는 어디서나 크기가 같다. `fixedDistance = orthoWidth ÷ 2`를 준다. 원근 view의 식에서 화면 폭이 덮는 길이가 `2 × 거리`(FOV 90도)이므로, 필요한 texel이 `계수 × 출력 폭 ÷ orthoWidth`가 된다. `boost`는 CVar 값만 곱한다. 폭이 아주 좁아도 준 값을 그대로 쓴다(4.2절).
- 그림 없이 변경만 보내는 프레임(`BuildFrame`에 view를 묻는 함수가 없다)은 앞 관찰 지점을 둔다.
- 반사 캡처의 위치는 관찰 지점으로 넣지 않는다. 까닭은 5.7.7절에 있다.
- 위치나 크기를 쓸 수 없는 view(비유한 값, 폭 0)는 관찰 지점을 만들지 않는다.
- 관찰 지점과 사용자는 World 번호를 갖고, 같은 번호끼리만 견준다. view의 절두체도 함께 준다(5.8.2절).

#### 5.7.5 CVar와 품질 등급(TS2c5)

| CVar | 기본 | 뜻 |
|---|---|---|
| `render.texture_streaming.enable` | true | 끄면 모든 텍스처의 목표가 전체 mip이 된다. 켜면 계획이 정한다 |
| `render.texture_streaming.pool_size_mb` | 1000 | 상주 풀. 0이면 제한이 없다(UE와 같다. UE는 이때 전송의 상한도 풀지만 여기서는 `temporary_mb`를 지킨다) |
| `render.texture_streaming.temporary_mb` | 50 | 진행 중인 전송의 상한 |
| `render.texture_streaming.max_uploads_per_frame`, `upload_mb_per_frame` | 0, 0(없음) | 한 프레임에 올리는 수와 바이트의 상한. [5.10.3절](05d-BudgetEnforcement.ko.md) |
| `render.texture_streaming.vram_percent`, `vram_reserve_mb`, `limit_to_vram` | 70, 1024, false | 풀을 장치 메모리에 맞춘다. [5.10.1절](05d-BudgetEnforcement.ko.md) |
| `render.texture_streaming.frames_per_update` | 5 | 계산을 시작해서 거둘 때까지의 프레임 수. 기록 10만 개마다 하나씩 더한다(5.7.2절) |
| `render.texture_streaming.mip_bias` | 0 | 모든 스트리밍 텍스처의 최대 mip을 줄인다 |
| `render.texture_group.quality_level`, `max_quality_level`, `memory_tier` | −1, −1, 0 | 그룹의 등급별 최대 크기를 고른다. 뒤의 둘은 시작할 때만 정한다. [5.10.2절](05d-BudgetEnforcement.ko.md) |
| `render.texture_streaming.boost` | 1 | 요구 크기에 곱한다 |
| `render.texture_streaming.hidden_scale` | 0.5 | 숨은 것의 요구 |
| `render.texture_streaming.max_hidden_boost` | 1.5 | view의 확대 배율 가운데 숨은 것에도 적용하는 최댓값 |
| `render.texture_streaming.max_screen_size` | 0(없음) | 표본 해상도(가로)의 상한 |

**어디에 두는가.** 변수의 정의와 등록은 Renderer다(`TextureStreamingCVars.cpp`). 품질 묶음 `quality.texture`가 Renderer에 있고, 묶음의 항목은 다른 모듈의 변수를 가리킬 수 없다(모듈마다 DLL인 빌드에서 그 주소가 상수가 아니다). 값은 `render::TextureStreamingSettings`(RenderData)로 묶어 읽고(`TextureStreamingSettingsFromCVars`), 호스트가 프레임마다 `TextureStreamer::ApplySettings`에 준다. 앞에서 준 값과 같으면 아무 일도 하지 않는다. 다르면 다음 계산부터 듣는다.

**품질 등급.** `quality.texture`의 등급 0–4가 풀을 400·600·800·1000·3000 MiB로, `boost`를 0.3·1·1·1·1로 정하고, `limit_to_vram`을 0–2에서 켠다(UE TextureQuality와 같다). UE의 등급 0·1은 `r.Streaming.MipBias`도 16·1로 정하지만 옮기지 않는다. UE에서 그 값은 `r.Streaming.UsePerTextureBias`(기본 켬)와 함께, 예산이 모자랄 때 텍스처마다 최대 해상도를 몇 mip까지 깎아도 되는지를 뜻한다. Rocks의 상주 계획은 그런 한도 없이 예산에 맞춘다(4.10절). UE의 등급이 함께 바꾸는 세 값도 아직 없다(TS3): 등급 0만 켜는 `r.Streaming.AmortizeCPUToGPUCopy`와 `MaxNumTexturesToStreamPerFrame` 1, 등급 0–2가 켜는 `r.Streaming.LimitPoolSizeToVRAM`(`Engine/Config/BaseScalability.ini:743–792`). 그룹의 품질 등급별·메모리 등급별 최대 크기와 bias(`maxLodSizeLow`–`maxLodSizeEpic`, `maxLodSizeSmaller`·`Smallest`, `lodBiasSmaller`·`Smallest`)도 쿠킹 메타에만 있고 아직 듣지 않는다(TS3). UE에서도 품질 등급별 크기는 `r.TextureGroupQualityLevel`이나 `r.TextureGroupMaxQualityLevel`을 정해야 듣고, 둘 다 기본은 -1(쓰지 않음)이다(`TextureLODSettings.cpp:39, 97–105, 297–316`).

**`mip_bias`.** 늘 빼는 mip이다. UE에서 `UsePerTextureBias`를 끈 것과 같다. 지형 height·weight 맵과 HierarchicalLOD 그룹에서는 빼지 않는다(UE `IsMaxResolutionAffectedByGlobalBias`, `ES/StreamingTexture.h:251–258`). 그 함수는 `IgnoreStreamingMipBias`를 켜고 강제로 상주시킨 텍스처와, 에디터에서 강제로 상주시킨 텍스처도 뺀다. Rocks에는 그 텍스처별 설정이 없고 에디터에는 아예 0을 주므로, 게임에서 강제로 상주시킨 텍스처는 UE의 기본처럼 bias를 받는다. 고정 목표인 등록(`Full` 사용자가 있는 것, 스트리밍을 끈 때)에서도 빼지 않는다. 크기를 재지 않는 사용자(`AddUnmeasuredUser`)의 텍스처는 계획에 있으므로 뺀다. 등록의 desc는 그대로 두고, 계획에 넣을 때 더한다. 에디터 뷰포트에는 0을 준다. 편집하는 텍스처가 저절로 흐려지면 안 된다(UE도 `GIsEditor`면 0이다).

**`boost`.** 관찰 지점의 배율에 곱한다(UE `AddViewInformation`). 그래서 `max_hidden_boost`가 곱한 값을 자른다.

**선택 mip.** `Package::OptionalPayload()`가 `Available`이고 장치가 그 크기를 만들 수 있으면 `optionalMipsAvailable`을 켠다. 가용 상태는 로드할 때 정해지고 판이 사는 동안 바뀌지 않으므로 등록한 뒤에 바꿀 일이 없다.
- 고정 목표도 두 번에 나눠 올린다. 먼저 필수 mip, 그다음 선택 mip이다. 한 전송이 두 파일을 읽으면 선택 파일의 실패가 필수 mip까지 막는다. 계획은 이미 그렇게 한다(4.3절).
- 선택 mip을 올리다 실패한 등록은 그 뒤로 선택 mip이 없는 것으로 본다. 고정 목표의 실패가 아니다. `ClearFailures`, `SetFixedMips`, `SetEnabled`가 다시 시도하게 한다.
- 모든 mip을 요구하는 사용자(`Full`)의 "준비됨"은 읽을 수 있는 mip이 모두 올라온 때다. 선택 mip도 기다린다. 이런 사용자는 mip 수를 적어 두고 쓴다. 필수 mip만 보고 준비됐다고 하면 뒤이어 올라온 선택 mip 때문에 적어 둔 수가 틀린다. 선택 mip을 읽지 못하면 그때 준비된 것이다.
- 한 번 준비된 것은 다시 "올리는 중"으로 돌아가지 않는다. 읽지 못했던 선택 mip을 다시 올리는 동안에도 전에 준비됐을 때의 mip이 있으면 준비된 것이다. 돌아가면 보이던 UI가 깜빡인다. 다 올라와 mip 수가 전과 달라지면 텍스처가 바뀌었다고 알린다. UI 해석기(`UiAssetBrushes`)는 캐시의 맨 위 mip을 보고 알며, 그 텍스처를 그리는 창과 보관 표면을 다시 그리게 한다.
- 렌더러도 적어 둔 mip 수를 그대로 믿지 않는다. 그래프에 들일 때 장치의 수를 쓴다(RenderBase 7.4절 `mipLevelsFromDevice`). 알림은 다음 프레임에 오므로, 그 사이의 프레임에서는 두 수가 다를 수 있다.

풀의 크기를 장치 메모리에서 정하는 것은 TS3이다(5.10.1절).

#### 5.7.6 머티리얼의 표본 배율(TS2c6)

UE는 머티리얼을 GPU로 그려 배율을 잰다(에디터의 레벨 빌드). Rocks는 번역이 만든 IR에서 구한다. 쿠킹할 때 장치가 없어도 되고 결과가 늘 같다. UE는 배율을 구하지 못하면 1로 본다. 실제 배율이 0.1이면 필요한 해상도의 10분의 1만 요구해 조용히 흐려진다. 여기서는 구하지 못한 것을 "재지 않음"으로 세어 모든 mip을 요구한다.

**1) 무엇을 구하는가.** 표본의 좌표를 UV 두 축에 대한 행렬로 본다. 좌표 성분마다 한 행이고, 값은 U와 V의 계수다. `UV × 4`는 (4, 0), (0, 4)다. 배율은 이 행렬의 작은 특이값이다. 좌표가 가장 느리게 변하는 방향의 빠르기다. 필요한 크기는 밀도를 배율로 나눈 값이다.
- 성분별 기울기의 작은 쪽을 쓰면 안 된다. `(U, U + 0.1V)`의 두 행은 길이가 모두 1쯤이지만 작은 특이값은 0.07이다. 비등방 필터는 작은 쪽을 따라 mip을 고르므로, 1을 쓰면 비등방 16에서 mip 셋이 모자란다.
- 행렬이 한 방향으로만 변하면(`UV.xx`, `Append(U, 0.5)`, 커브 atlas) 작은 특이값이 0이고, 재지 않음이다. 이런 텍스처는 대개 작다.
- 정사각이 아닌 텍스처와 UV가 한쪽으로 늘어난 메시는 비등방 필터에서 조금 모자랄 수 있다. 밀도를 값 하나로 재는 데서 오는 한계이고 UE도 같다.

**2) 따라가는 식.** 값의 성분마다 상태가 넷이다.

| 상태 | 뜻 |
|---|---|
| 곱 | 픽셀 사이에 변하지 않고, 상수 × 파라미터 인수들로 쓸 수 있다 |
| 변하지 않음 | 픽셀 사이에 변하지 않지만 값은 모른다(`Time`, 컬렉션 값 등) |
| 선형 | UV 채널 하나의 U·V 계수 둘 × 파라미터 인수들 + 변하지 않는 값 |
| 모름 | 나머지 모두 |

변하지 않음은 IR의 빈도로 정하지 않는다. `Time`도 화면 좌표도 빈도가 같은 문맥 값이 있기 때문이다. 문맥 값은 표의 `MaterialDerivative::Zero`이고 인자도 변하지 않을 때(UE 선언이 `Zero`여도 픽셀마다 다른 `PrecomputedAoMask`와 `TangentToWorld`는 표에서 `Zero`가 아니다. 입자 값은 리본에서 픽셀마다 다르지만, 입자를 그리는 쪽은 재지 않는 사용자라 배율을 쓰지 않는다), 연산은 피연산자가 모두 변하지 않을 때다. 정점 단계에서는 빈도가 `Instance` 이하인 문맥 값만 그렇다.

| 연산 | 결과 |
|---|---|
| 상수, 수 파라미터의 성분 | 곱. 파라미터의 기본값은 넣지 않고 인수로 둔다 |
| `TextureSize`, 컬렉션 값 | 변하지 않음 |
| `TexCoord(k)` | 정점 단계면 채널 k의 선형. 픽셀 단계면 정점 결과 `CustomizedUv<k>`를 정점 단계로 이어 따라간다. 그 결과가 없으면 채널 k의 선형 |
| `Interpolate` | 피연산자를 정점 단계로 따라간다 |
| 성분 고르기, 묶기, `Splat` | 성분별로 그대로 |
| `Convert` | 실수로 바꾸면 그대로. 정수와 Bool로 바꾸면 "그 밖의 산술"과 같다 |
| `Negate` | 계수의 부호를 뒤집는다 |
| `Frac`, `AddressDemote`, 변하지 않는 값으로 나눈 `Fmod`와 `Modulo` | 픽셀 단계의 선형은 그대로. 정점 단계의 선형은 모름. 변하지 않는 값은 변하지 않음 |
| 더하기, 빼기 | 선형과 변하지 않는 값이면 선형 그대로. 선형 둘은 채널과 인수들이 같을 때만 계수를 더한다. 빼기는 오른쪽 계수의 부호를 뒤집는다. 변하지 않는 값 둘은 변하지 않음 |
| 곱하기 | 곱과 선형이면 계수를 곱하고 인수들을 합친다. 선형 둘, 선형과 변하지 않는 값은 모름 |
| 나누기, `Reciprocal` | 나누는 쪽이 곱일 때만. 인수는 나누는 인수가 된다. 0으로 나누면 값을 모른다 |
| `Dot` | 성분별로 곱해 더한다. 한쪽이 같은 각도의 cos와 sin으로 된 행이면 회전이다(아래) |
| 그 밖의 산술 | 피연산자가 모두 변하지 않으면 변하지 않음. 아니면 모름 |
| 그 밖의 모든 연산(표본, Custom HLSL, 라이브러리 함수 등) | 모름 |

- 정점 단계의 `Frac`은 기울기를 지키지 않는다. `CustomizedUv0 = Frac(UV × 4.1)`이면 사각형의 정점 값이 0과 0.1이고, 그 사이를 보간한 좌표의 배율은 4.1이 아니라 0.1이다.
- 결과는 값과 단계의 쌍마다 기억한다. IR이 같은 값을 합치므로 픽셀과 정점의 `TexCoord(k)`는 값 번호가 같다. 맞춤 UV가 연결되지 않아도 `CustomizedUv<k>`는 있고 그 식은 정점의 `TexCoord(k)`다. 값 번호로만 기억하면 끝없이 돈다.
- 인수는 성분마다 넷까지다. 넘으면 모름이다.
- 노이즈나 시차(`BumpOffset`)를 더한 좌표, world 좌표, 스크린 좌표는 모름이다. `TextureCoordinate`의 unmirror도 모름이다(±1을 곱한다).
- custom primitive data로 덮는 파라미터는 문맥 값이라 곱하면 모름이다. 컬렉션 값도 곱하면 모름이다.

**회전.** `Rotator`는 `Dot((cos a, −sin a), p)`와 `Dot((sin a, cos a), p)`를 묶는다. 회전은 특이값을 바꾸지 않으므로, 두 결과를 돌리기 전의 p의 두 성분으로 적고 회전 표시를 붙인다. 표시는 (각도, p, 도는 방향)마다 하나다.
- 조건: 각도가 변하지 않는다. 행의 두 성분이 같은 각도의 ±cos와 ±sin이다. p의 두 성분이 선형이고, 회전 표시가 없거나 한 회전의 두 결과다.
- 표시가 붙은 성분에 변하지 않는 값을 더하는 것은 된다. 곱하면 표시도 (표시, 곱한 값)으로 바뀐다. 다른 선형과 더하면 모름이다.
- 좌표로 쓸 때 한 회전의 두 결과가 하나씩 함께 있어야 한다. 하나만 쓰거나(`rot.xx`), 표시가 다르면(두 성분에 다른 값을 곱했거나 거울상의 행) 재지 않음이다. 90도 돌면 두 성분이 서로 바뀌므로 하나만으로는 알 수 없다.
- 각도가 상수여도 같다. IR은 상수의 cos와 sin을 접지 않는다.

**3) 표본.** 텍스처 종류와 mip 방식에 따라 다르다.

| 종류 | 보는 좌표 |
|---|---|
| 2D, External | 두 성분 |
| 2D 배열 | 앞의 두 성분. 층 번호는 mip을 고르는 데 쓰이지 않는다 |
| 3D | 세 성분 |
| 큐브, 큐브 배열 | 재지 않음. 좌표가 방향이다 |
| SVT, 런타임 가상 텍스처 | 읽지 않음. 상주를 따로 관리하고 번호 공간도 다르다 |

| mip 방식 | 배율 |
|---|---|
| 하드웨어 미분 | 좌표의 배율 |
| bias | 상수면 좌표의 배율 × 2^bias. 아니면 재지 않음 |
| 명시 미분 | 두 미분이 같은 값의 `Ddx`와 `Ddy`면 그 값의 배율. 아니면 재지 않음 |
| 명시 LOD, gather, decal 표본, 정점 단계의 표본 | 재지 않음. mip을 거리와 상관없이 고른다 |

- 기본 텍스처 노드는 자동 view mip bias 때문에 bias 방식이다. bias에서 문맥 값 `MaterialTextureMipBias`를, 명시 미분에서 `MaterialTextureDerivativeMultiply`를 먼저 뗀다. 이 둘은 관찰 지점의 `sampleWidth`(5.7.4절)가 이미 센다.
- 좌표의 모든 성분이 선형이거나 변하지 않아야 하고, 선형인 성분의 UV 채널이 모두 같아야 한다. 변하지 않는 성분은 계수가 0인 행이다. 아니면 재지 않음이다. 항목의 채널은 하나이고, 채널마다 밀도가 다르기 때문이다.
- 변위(`Displacement`) 결과에서 닿는 표본은 재지 않음이다. Polyte가 맞춤 UV를 계산한 뒤의 채널로 따로 기울기를 만들므로(`MeshPassPolyteCorner.rsh`) 위의 식과 다르다.
- 표본이 아니면서 텍스처의 내용을 읽을 수 있는 값(Custom HLSL의 인자)도 재지 않음이다. UE의 `RecordTextureStreamingInfo`는 이런 텍스처의 좌표를 사람이 알려 주는 노드다. Rocks의 노드는 텍스처를 넘기기만 한다. 좌표를 알려도 HLSL 안에서 다르게 읽을 수 있으므로 모든 mip을 요구하는 쪽을 둔다. 크기만 읽는 것(`TextureSize`)은 요구가 없다.

**4) 저장.** 번역이 IR에서 구해 번역 너겟의 part 6에 적고, `MakeMaterialArtifact`가 `MaterialArtifact::textureSamples`와 `textureSampleFactors`로 옮긴다. 너겟에서 다시 만든 머티리얼은 IR이 없으므로 너겟에 있어야 한다.
- 항목 하나는 slot 번호, 종류(읽지 않음, 재지 않음, 잰 값), UV 채널, 계수(세 행 × U·V), 인수의 범위다. 인수 하나는 artifact 파라미터 번호, 그 성분, 적용할 행, 곱하는지 나누는지다. artifact 파라미터 번호는 `MaterialArtifact::parameters`로 `Material::parameters`에 잇는다. 상수 프로그램과 같다. 너겟은 여러 머티리얼이 함께 쓰므로 `Material::parameters` 번호를 모른다.
- 같은 slot을 여러 번 표본하면 내용이 다른 것마다 항목을 둔다. 재지 않음이 하나라도 있으면 그것만 둔다. 표본하지 않는 slot에는 "읽지 않음"을 적는다. 그래서 모든 slot에 항목이 하나 이상 있고, slot 번호 순이다.
- `ValidateMaterialArtifact`가 보는 것: 모든 slot에 항목이 있고 순서대로인지, 재지 않음과 읽지 않음은 그 slot에 혼자인지, SVT와 런타임 가상 텍스처 slot은 읽지 않음인지, 채널 0–7, 계수가 유한한지, 인수의 범위(더할 때 넘치지 않게)와 행마다 넷 이하인지, 인수의 파라미터 번호가 표 안이고 성분 번호가 0–3인지. 틀리면 CorruptData다. 파라미터의 종류는 보지 않는다. 어느 종류든 값 넷이 있어 읽어도 안전하다.
- 머티리얼 캐시는 이 검증보다 먼저 읽는다(검증은 렌더러가 머티리얼을 받을 때 한다). 그래서 배율을 계산하는 함수가 번호를 스스로 확인하고, 벗어나면 재지 않음으로 본다.
- 셰이더 집합 id에는 넣지 않는다. 셰이더는 이 값을 읽지 않는다. 배율만 다른 머티리얼은 셰이더를 함께 쓴다.
- 올리는 버전은 `MaterialTranslationValueVersion`, `MaterialTranslationNuggetId`의 버전, `MaterialCookProcessorId`와 `MaterialInstanceCookProcessorId`의 버전이다. 모든 머티리얼이 다시 쿠킹되지만 셰이더 묶음은 그대로다. 뒤에 이 절의 규칙만 고치면 `MaterialTranslationRuleVersion`을 올린다. 다시 쿠킹하지 않은 패키지는 항목이 없어 CorruptData다.
- `MaterialBase::textureSamplingScales`와 그 타입은 지운다. 채우는 곳이 없다. 안정 ID는 `retire`로 남긴다.

**5) 읽기.** 머티리얼 캐시가 인스턴스의 파라미터 값으로 인수를 계산해 `MaterialRenderInfo::textureScales`에 텍스처 표 번호, UV 채널, 배율을 준다(`MaterialTextureScale`). 배율 0은 재지 않음이다. 같은 텍스처와 채널의 항목은 가장 작은 배율 하나로 합친다.
- 값은 셰이더처럼 float로 줄인 뒤 계산한다. 인수가 유한하지 않거나, 나누는 값이 0이거나, 계산한 배율이 0이거나 유한하지 않으면 재지 않음이다.
- 품질과 형식이 다른 artifact가 여럿이면 모두 모은다. 어느 것을 그릴지는 렌더러가 나중에 고른다. 요구가 실제보다 클 수는 있어도 작을 수는 없다.
- 저장하지 않은 기본값을 바꾸면(`RefillDrafts`) 배율도 다시 계산한다.
- 실행 중 머티리얼(`RuntimeMaterialRenderCache`)은 새 사본을 만들 때 항목 전체(텍스처, 채널, 배율)를 앞 사본과 견준다. 하나라도 다르면 텍스처가 바뀐 것과 같이 알린다(`HaveTexturesChanged`). 부모를 다시 저장해 식만 바뀐 때도 이것으로 안다. 배율과 상관없는 파라미터의 애니메이션은 사용 기록을 다시 만들지 않는다.
- 렌더 장면은 항목마다 `슬롯 밀도[UV 채널] × 객체 scale ÷ 배율`을 적는다. 배율이 0이거나, 채널이 4 이상이거나(밀도는 채널 넷까지 잰다), 그 채널의 밀도가 0이면 재지 않은 것으로 센다. "읽지 않음"은 적지 않는다.

#### 5.7.7 다시 그리기와 완료 판단(TS2c7)

전송은 handle을 바꾸지 않는다. 그래서 텍스처의 내용이 바뀐 것을 handle로 아는 쪽은 mip이 바뀐 것을 모른다.

**처음 올라오기.** 텍스처를 새로 쓰기 시작한 뒤 그 쓰임에 필요한 mip이 다 올라올 때까지를 "처음 올라오는 중"이라고 부른다. `TextureStreamer`가 에셋과 World마다 지켜본다(World로 나누는 규칙은 5.8.2절). 아래의 그림자 캐시와 캡처가 함께 쓴다.
- 지켜보기를 시작하는 때: 새 사용자를 더함(`AddUser`), 사용자가 새 텍스처를 쓰기 시작하거나 쓰던 텍스처의 쓰임의 종류를 바꿈(`SetUses`), 첫 재지 않는 사용자, 쓰임이 있는 텍스처의 등록, 새 판으로 바꿈(`MakePrimary`). 이미 모든 mip이 있으면 시작하지 않는다. 배율이나 위치만 바뀐 것은 카메라가 다가온 것과 같으므로 시작하지 않는다.
- 끝나는 때: `IsUserSettled`(5.7.4절)와 같은 판단이다. 필요한 mip 수는 계획이 정한 수이고, 기다리는 동안 줄기만 한다. 그래서 카메라나 물체가 계속 움직여도 끝난다. 읽지 못한 텍스처도 끝난 것이다. 쓰임이 없어지거나 등록을 지우면 그만둔다.
- 그 World의 관찰 지점이 없던 계산은 필요한 크기를 모르므로 끝내지 않는다. 메모리가 모자란 동안에는 끝내지 않되, 기다리는 쪽에는 0개라고 알린다(`SettlingTextures`).
- 지켜보는 동안 또 새로 쓰기 시작하면 지금 것이 끝난 뒤 한 번 더 본다. 매 프레임 새 물체가 같은 텍스처를 쓰기 시작해도 앞의 것은 끝난다. 앞의 것을 볼 계산이 아직 시작하지 않았으면 같은 계산이 함께 보므로 한 번으로 친다. 한 프레임에 여러 물체가 나타나도 기다림이 길어지지 않는다.
- 끝났을 때 mip이 늘었으면 그 에셋에 새 번호를 준다(`SettledRevision`). 번호는 streamer 안에서 늘기만 한다.

**에디터 뷰포트.** 끝난 전송이 있는 프레임은 셸에 내용이 바뀌었다고 알린다(`NotifyContentChanged`). `IsSettled`가 거짓인 동안은 유휴 대기에 들어가지 않는다(셸의 background update가 `ShellSceneRendering::AreTexturesSettled`를 본다). 그래야 Realtime을 끈 뷰포트도 선명해질 때까지 다시 그린다. 장면의 `texturesSettling`(아래)이 거짓이 된 프레임에도 그 장면의 뷰포트를 다시 그린다(`RenderSceneSubsystem::TakeTextureWaitEnded`). 기다림은 마지막 전송보다 늦게 끝나거나 전송 없이 끝날 수 있고, 렌더러는 그 뒤의 프레임에서 미룬 캡처를 찍는다. `HasPendingWork`에는 넣지 않는다. 썸네일과 저장하지 않은 편집본이 그것이 거짓이 되기를 기다리는데, 움직이는 물체가 있는 장면에서는 `IsSettled`가 늘 거짓일 수 있다.

**완료를 기다리는 쪽.** `SceneLoadsInFlight`는 바꾸지 않는다. 노출과 시간 이력의 시작, 준비 중 안내, 에셋을 못 찾았다는 판단이 이것을 쓰는데, 텍스처가 선명해지는 것과는 상관이 없다. 다 선명한 그림이 필요한 쪽만 따로 기다린다.

| 쪽 | 기다리는 것 | 상한 |
|---|---|---|
| 썸네일(`ThumbnailSceneView`, 판단은 `ThumbnailFrameGate`) | `IsSettled` | 로드가 끝난 뒤 120프레임. 다른 뷰포트에서 물체가 움직이면 끝내 참이 되지 않을 수 있다 |
| 메시와 머티리얼 미리보기의 자체 검사 | `SettlingTextures`가 0 | 검사의 시간 상한 |
| Sandbox의 장면 캡처(`IsSceneLoading`) | 그 World의 `SettlingTextures(world)`가 0이고 `IsSettled` | 캡처의 마감 프레임 |
| 반사 캡처와 sky 캡처의 첫 촬영 | 그 World의 `SettlingTextures(world)`가 0 | World마다 로드가 끝나고 view가 생긴 뒤 120프레임 |

**반사 캡처와 sky 캡처.** 렌더러는 로드가 끝난 프레임에 찍는다. 그때 텍스처는 대개 꼬리만 있어서 흐린 하늘과 벽이 cube에 남는다. 그래서 아직 보인 적이 없는 캡처는 처음 올라오는 텍스처도 기다린다.
- 게임 lane이 `SceneChangeList::texturesSettling`으로 알린다. `pendingLoads`가 0인데 처음 올라오는 텍스처가 있는 프레임이다. 이런 프레임을 World마다 120까지 세고, 넘으면 0개가 될 때까지 거짓을 보낸다. 렌더러와의 연결을 떼면 센 것을 버린다. 다음 연결의 캡처는 처음 찍는 것이다.
- 그 World의 관찰 지점이 하나도 없는 프레임은 세지 않는다. 상한을 넘기 전이면 참을 보낸다. 필요한 크기를 모르므로 텍스처는 꼬리에 머무른다. 이 프레임을 세면 첫 view가 생기기 전에 상한을 다 써서, 처음 보이는 프레임에 흐린 텍스처로 찍는다. view가 없으면 캡처를 볼 사람도 없으므로 얼마나 기다려도 된다.
- 보이던 캡처는 기다리지 않는다. 찍은 그림이 다음 계획까지 남아 있으면 보인 것이다. 다시 찍은 그림에 메시가 빠져 되돌린 것도 보이던 것이다. 기다리면 그동안 반사나 sky 조명이 사라진다. 처음 찍은 그림이 바로 모자랐던 것은 보인 적이 없으므로 기다린다. 한도 밖으로 밀려 자리를 놓은 반사 캡처는 보여 줄 그림이 없으므로 새것과 같다. 다시 찍기 요청, 움직이는 캡처, 계속 찍는 캡처(`runtimeCapture`), 바뀐 sky가 텍스처 때문에 멈추지 않는다. 실시간 sky도 같다. 새 캡처가 기다리는 동안에도 계속 찍는 캡처는 이미 찍은 것끼리 돈다. 지정 cube를 쓰는 캡처도 기다리지 않는다.
- 기다리는 캡처가 있으면 첫 적재가 끝난 것으로 보지 않는다. 그래서 기다림이 끝난 프레임에 프레임당 수(`capturesPerFrame`)와 상관없이 모두 찍는다.
- 캡처의 위치를 관찰 지점으로 넣지 않는다. 한 면이 128 texel이고 화각이 90도이므로, 텍스처 한 장의 폭만큼만 떨어져도 꼬리의 64 texel로 충분하다. 관찰 지점은 계산의 비용을 캡처 수만큼 늘린다. UE도 넣지 않는다(`ThumbnailHelpers.cpp`의 `AddViewInformation`은 썸네일에만 있다).

**한 번 그려 두는 것.** 마스크, WPO, PDO, 변위를 쓰는 머티리얼은 그림자 캐시와 voxel에 모양을 남긴다. 물체는 꼬리만 있어도 바로 그리므로(5.7.4절), 흐린 마스크로 그린 그림자가 남을 수 있다.
- `TextureRenderInfo::settledRevision`이 에셋의 번호다. `RenderSceneConnection`은 모양이 텍스처에 달린 머티리얼(`MaterialRenderInfo::hasTexturedShape`)마다 자기 텍스처들의 가장 큰 번호를 적어 둔다. 커졌으면 렌더러에 텍스처 내용이 바뀌었다고 알린다(`RenderMaterialUpdate::textureContentRevision`). 렌더러는 그 머티리얼의 그림자와 voxel만 다시 그리고 셰이더나 그리기 목록은 다시 만들지 않는다.
- 번호를 견주는 일은 streamer의 마지막 번호가 바뀐 프레임에만 한다. packet이 거부되면 다음 프레임에 다시 보낸다. 추가나 교체를 보내면 그것이 새 번호를 싣는다.
- 런타임 머티리얼은 스스로 세는 번호(삽입 텍스처의 내용)가 이미 있다. 연결이 센 것을 더해 보낸다. 둘 다 늘기만 하므로 어느 쪽이 바뀌어도 값이 달라진다.
- 그 뒤의 오르내림에는 다시 그리지 않는다. 카메라가 움직일 때마다 캐시를 다시 그리게 되기 때문이다. UE는 처음에도 다시 그리지 않는다.
- 모양이 텍스처와 상관없는 머티리얼은 넣지 않는다. 색만 다르고, 꼬리의 평균 색은 큰 mip과 같다. Radia의 표면 캐시는 스스로 조금씩 다시 그린다.

#### 5.7.8 시험

- **`TextureStreamer`**: 기록 장치와 메모리 소스를 쓴다.
  - 가까워지면 올리고 멀어지면 내림. 등록보다 먼저 온 기록. 등록을 지웠다 다시 해도 남는 기록. 계산 중의 더하기와 빼기.
  - 전송 중 `Remove`, 새 판으로 바꾼 뒤 늦게 온 옛 결과, 같은 프레임의 `Remove`와 요청.
  - 고정 목표: 올리는 중에 바꿈, 풀면 계획으로 돌아감, 임시 상한과 큰 텍스처, staging을 나눠 올림, 실패.
  - 관찰 지점이 없을 때의 재지 않는 사용자. worker 수 0과 6의 결과가 같음. 등록 순서를 바꿔도 예산에서 깎이는 텍스처가 같음. `IsSettled`. 계산 중과 읽는 중의 `Shutdown`.
  - lane 스레드가 전송을 쥐고 있을 때의 `Remove`와 `Shutdown`. 다른 일로 바쁜 worker. 다시 시도해 성공한 뒤의 내림. 고정 목표보다 큰 mip을 읽다 실패한 전송. 고정 목표가 실패한 mip을 계획이 다시 시도함. 고정 목표가 쓰는 바이트의 합.
  - 전송의 단계마다 난 메모리 부족: 다시 할 수 있는 것과 없는 것, 쉬는 `Tick` 수, 쉬는 동안의 내림. 내리는 중의 `KeptMips`.
  - 프레임을 한 번도 그리지 않고 여러 번 전송해도 staging과 옛 텍스처가 돌아옴.
  - 처음 올라오기(5.7.7절): 시작하는 때마다 하나씩과 시작하지 않는 때(이미 전체, 배율과 위치만 바뀜). 움직이는 카메라, 읽기 실패, 메모리 부족, 관찰 지점이 없던 계산. 지켜보는 중의 새 쓰임, 쓰임과 등록이 사라짐, 자리를 다시 쓴 에셋. mip이 늘지 않았으면 번호가 그대로임.
- **계획**: 고정 거리, 동점 키, 임시 상한보다 큰 전송이 정한 때(4.5절)에만 시작됨, 아무도 쓰지 않는 텍스처가 가장 먼저 깎임.
- **장치**: mip 구간 복사를 형식마다(정사각이 아닌 크기, BC7, ETC2, ASTC) 명시 mip으로 읽어 견줌. OpenGL ES의 저장소 오류 확인은 가짜 함수 표로 본다.
- **캐시**: 꼬리만 올림, `Full` 사용자가 먼저일 때와 나중일 때(handle이 같음), `Full` 사용자가 떠난 뒤, 전체를 올리지 못한 `Full`, sidecar를 열 수 없는 텍스처, 패키지 안의 텍스처가 전과 같음, 새 판의 상주 mip 수, 새 판을 채우는 중의 다시 저장, 실행 중에 켜고 끄기(한 프레임 안에서도), 실패한 텍스처의 회복 알림, 선택 mip까지 기다리는 `Full`과 그것을 다시 올리는 동안의 "준비됨", 바꾼 뒤의 비스트리밍 바이트.
- **쿠킹 텍스처로 끝까지**: sidecar로 쿠킹한 텍스처를 `AssetManager`로 읽어 전체 mip의 픽셀을 비교한다. 메모리 소스만 쓰면 배치가 틀린 것을 놓친다.
- **장면**: 섹션이 텍스처를 나눠 쓰는 컴포넌트, 이동, 머티리얼 교체, 런타임 머티리얼의 텍스처 변경, 인스턴스, 스플라인, 스킨 메시, 뒤집은 scale, 재지 않는 사용자와 함께 쓰는 텍스처, 직교 view, 다시 그리지 않는 view, view 여러 개.
- **렌더러의 가져오기**: 적어 둔 mip 수가 장치보다 많거나 적은 텍스처(광원, 프로필, sky cube).
- **다시 그리기**: 마스크 머티리얼은 처음 올라온 뒤 내용 번호가 한 번 오르고 불투명은 그대로임. 거부된 packet, 교체를 기다리는 중, 늦게 추가된 머티리얼, 런타임 머티리얼의 두 번호. 첫 반사 캡처와 sky 캡처만 기다림, 상한, 로드 중에는 세지 않음, 다시 찍기와 계속 찍기는 멈추지 않음. 기다림이 끝난 장면의 뷰포트만 한 번 다시 그림. 썸네일의 상한.
- **쿠킹**: UV 밀도의 기준값(UE 식을 손으로 푼 값), 덮어쓴 슬롯, UV 없는 채널. 표본 배율의 식마다 하나씩과 실제 노드 그래프, 저장의 왕복과 손상.
