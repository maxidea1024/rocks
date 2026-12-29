# GPU 자원과 실행 중 render target

[Render target 텍스처 설계](README.ko.md)의 일부.

## 5. GPU 자원

### 5.1 만들기

`TextureRenderCache::Update`가 lease를 연 객체가 `RenderTargetTexture`이면 업로드 대신 만든다.

1. `RenderTargetTextureDesc`(차원, 크기, 형식, mip 수, storage, clear 색, 샘플러)를 필드에서 만든다. 게임 lane의 값 사본이다.
2. handle을 예약하고 lane 작업 `CreateRenderTargetOnLane`을 올린다. 용도는 `RenderTarget`이고, `supportsStorage`면 `RenderTarget | Storage`다. 이 용도의 텍스처는 늘 샘플링할 수 있다. handle은 다른 텍스처처럼 그 판에 담으므로 `Shutdown`이 같은 순서로 놓는다.
3. 같은 작업이 모든 층과 mip을 clear 색으로 지운다. GPU가 쓰는 텍스처의 처음 내용은 정해지지 않으므로 지우기 전에 읽히는 때가 없어야 한다.
4. 통지가 오면 Ready다. `TextureRenderInfo`에 `isRenderTarget`과 `supportsStorage`를 더한다.

- **지우는 방법.** 패스의 load clear는 mip과 층 하나씩이라, 층 2048개에 mip 12개면 패스가 24,576개다. RT2에서 `Device::ClearRenderTexture(handle, 색)`을 더한다. D3D11과 D3D12는 mip마다 모든 층을 담은 render target view 하나를, Vulkan은 `vkCmdClearColorImage` 한 번을, GLES와 Metal은 (mip, 층)마다 지우기를 쓴다. 색은 패스의 clear와 같은 `ClearColor`(float 넷)이고, 정수 형식이면 패스처럼 정수로 바꾼다. 바꾸는 식은 `ResolveClearColor` 하나이고 다섯 백엔드가 함께 쓴다: 0 쪽으로 버리고, 형식의 범위로 자르고, NaN은 0이다. 에셋의 clear 색도 float이라 정수 색을 따로 받지 않는다. 소유 스레드가 기록 밖에서만 부른다(기록 중이면 `Busy`). GLES는 기록 중인 패스의 framebuffer를 바꾸지 않고는 지울 수 없기 때문이다. 앞서 쌓은 업로드 뒤, 다음 제출보다 먼저 실행된다.
- **샘플러만 바꾸기.** 장치는 텍스처마다 기본 샘플러를 갖는다. 저장한 에셋의 필터나 주소만 바뀌었을 때 내용을 지키도록 `Device::SetTextureSampler(handle, 샘플러)`를 더한다. handle과 내용은 그대로이고 그 텍스처의 view도 함께 바뀐다. 소유 스레드가 기록 밖에서만 부른다. 비교 샘플러로 바꾸거나 되돌리는 것은 거절한다.
- mip이 둘 이상이고 형식이 compute를 받으면 storage 용도도 켠다(UE `GetCreateFlags`). 이때도 `supportsStorage`는 거짓이다. 밖에서 UAV로 쓰는 것은 여전히 거절한다.
- 같은 에셋을 여러 World가 쓰면 GPU 텍스처는 하나다(UE와 같다).

### 5.2 크기와 형식 바꾸기

실행 중에는 `TextureRenderCache::ReshapeRenderTarget(RenderTargetRef, RenderTargetShape)`와 `RuntimeRenderTargetStore::Reshape`다. `RenderTargetShape`는 크기(층, 깊이 포함), 형식, mip 자동 생성 여부다. 차원과 storage 여부는 바꾸지 못한다. 에셋과 실행 중 render target이 같은 규칙을 따른다. 이 문서의 "크기 바꾸기"는 셋 모두를 말한다. 에셋 객체의 필드는 바꾸지 않는다. UE는 객체의 값을 바꾸므로 저장하면 남는다. Rocks에서 저장되는 값은 편집만 바꾼다.

저장하지 않은 편집은 편집본(RocksStrata 50장)으로 온다. 이 캐시에는 다시 저장한 것과 같은 새 판이다. 편집 통지를 따로 받지 않는다.

캐시 항목에는 지금 판과 다음 판의 자리가 하나씩 있다. 저장과 크기 바꾸기가 그 자리를 두고 다투지 않도록 규칙을 정한다.

1. 항목은 실행 중에 정한 모양을 따로 갖는다. 원하는 desc는 늘 "가장 새 에셋 필드 + 실행 중 모양"이다.
2. 저장이나 크기 바꾸기가 오면 원하는 desc를 다시 계산한다. 가장 새 판과 차원, 크기, 형식, mip 수, 용도가 같으면 GPU 텍스처와 내용을 그대로 두고 샘플러와 clear 색만 고친다. 편집, Undo, 저장은 관계없는 필드만 바꿔도 새 에셋 판을 만들기 때문에 이 규칙이 없으면 내용을 잃는다.
3. 다음 판을 만드는 중이면 원하는 desc만 적어 둔다. 그 판이 나온 뒤에 마지막 desc로 하나를 더 만든다. 틱마다 크기를 바꿔도 읽는 쪽이 새 판을 보게 된다.
4. 항목이 가장 새 에셋의 lease를 갖는다. GPU 텍스처는 패키지를 빌리지 않으므로 판마다 둘 필요가 없다. lease가 없으면 에셋이 상주에서 빠져 뒤의 저장을 알아채지 못한다.
5. 실행 중 모양은 에셋의 크기, 형식, mip 필드가 바뀌거나 마지막 `Release`가 오면 없어진다.
6. 새 판을 만들지 못하면 지금 판이 남고 Error 하나를 남긴다. 원하는 desc가 바뀔 때까지 다시 하지 않는다. `refreshFailed`는 저장한 에셋의 값이 아직 어느 판에도 들어가지 못했을 때만 참이다. 실행 중에 바꾼 모양만 실패했으면 거짓이다. 지금 판이 에셋의 값 그대로이기 때문이다. 저장한 값이 실패한 뒤에 모양을 바꾸어 판을 만들면 그 판이 에셋의 새 판이고 `refreshing`이다.
7. 새 판의 내용은 clear 색이다.

다시 저장한 에셋은 다음 판과 따로 읽는다. 다 읽은 뒤에 원하는 desc에 반영하므로, 만드는 중이거나 이미 쓴 판을 저장이 버리지 않는다. 저장한 에셋이 render target이 아니게 됐으면 만들던 판을 버리고 보통 텍스처의 새 판으로 올린다.

실행 중의 크기 바꾸기는 머티리얼의 새 판을 막지 않는다. `MaterialRenderCache`는 텍스처가 `refreshing`이면 기다렸다가 머티리얼을 바꾸는데, 실행 중에 모양만 바꾸는 동안은 `refreshing`이 거짓이다. 지금 판의 handle로 그려도 옳고, 바뀌면 텍스처만 갈아 끼운다. 다시 저장해서 생긴 새 판은 다른 텍스처처럼 `refreshing`이다. 차원까지 바뀌었을 수 있기 때문이다.

**지금 모양 묻기.** 게임 lane의 `FindRenderTargetShape(id)`는 원하는 desc의 크기, 형식, mip 수를 준다. 바꾸기를 부른 직후에도 새 값이고, GPU 텍스처가 만들어졌는지는 상관없다. 에셋을 아직 읽는 중이면 `NotReady`다. Plume의 CPU 스크립트가 쓴다.

**쓰는 쪽의 handle.** `WriteTarget(id)`는 `RenderTargetWriteTarget{handle, 차원, 크기, 형식, mip 수, storage 여부, 판 번호}`를 준다. 다음 판이 있으면 다음 판의 것이다. 만들기 작업이 lane 줄에서 앞서므로 크기를 바꾼 틱에 쓴 것도 새 텍스처에 남는다. 읽는 쪽은 `PublishNext`가 바꿀 때까지 옛 텍스처를 본다.

- 이 값은 캐시의 다음 `Update` 전까지만 쓴다. 프레임마다 다시 묻는다.
- 쓰는 쪽도 `Acquire`해야 한다. 아직 읽는 중이면 `NotReady`, 실패했으면 그 오류다.
- 한 번이라도 `WriteTarget`으로 나간 판을 버릴 때는 곧바로 Retire하지 않는다. 바뀐 옛 판과 같은 줄에 넣어 그 handle을 실은 packet이 끝난 뒤에 놓는다. `PublishNext`는 지난 호출 뒤로 줄에 들어간 수를 모두 알리므로, 바뀐 항목이 없어도 연결이 놓을 때를 안다.
- 마지막 `Release`는 나간 판이 있어도 바로 놓는다. 쓰는 쪽은 그 값을 실은 packet을 낸 뒤에 놓는다.
- 마지막 `Release` 뒤에는 내용이 남지 않는다. UE는 객체가 살아 있으면 내용도 남는다. 내용을 지켜야 하는 쪽이 계속 `Acquire`한다.

**판을 바꾸는 자리.** `PublishNext`는 장면 연결의 `BuildFrame`만 부른다. 장면 연결 없이 캐시만 쓰는 프로그램(UI만 그리는 호스트)은 프레임 시작에 직접 불러야 한다. RT5b에서 UI 쪽 호출을 더한다.

### 5.3 쓰기

쓰기는 렌더 lane의 일이다. 두 길이 있다.

- **렌더 그래프 안:** `WriteTarget`의 handle을 그래프에 `ImportTexture`로 넣는다. import한 자원에 쓰는 pass는 지워지지 않는다. 한 프레임에 여러 pass나 여러 view가 차례로 쓸 수 있다. 한 pass가 같은 텍스처를 읽으면서 쓰면 그래프가 거절한다. 출력 대상에 바로 합성하는 단순 요소의 sprite가 그 대상을 읽으면, 렌더러가 그 sprite를 그리지 않고 한 번 알린다(그렇지 않으면 view 전체가 실패한다). 장면을 그리는 머티리얼과 후처리 머티리얼은 중간 텍스처에 그리므로 자기 view의 출력 대상을 읽어도 되고, 그 view가 쓰기 전의 내용이 보인다. 읽는 pass도 그 텍스처를 그래프에 선언해야 한다. 선언이 있어야 같은 프레임의 쓰기 뒤에 상태 전이가 들어가고, compute queue에서 쓴 것을 graphics queue가 기다린다(그래프의 fork·join은 import한 자원도 똑같이 다룬다). 렌더러는 머티리얼이 읽는 텍스처를 pass마다 이미 선언한다(`ImportTextureOnce`). 다만 쓰는 쪽과 읽는 쪽이 같은 handle을 따로 import하면 그래프에는 서로 모르는 자원 둘이 된다. 그래서 그래프가 같은 handle의 import를 하나로 묶는다(RenderBase 7.4절, RT4). volume의 깊이 한 장에 그리려면 import할 때 깊이를 준다(`GraphImportOptions::depth`). 쓰는 쪽은 `RenderTargetImportOptions(desc)`로 import 설정을 얻는다.
- **렌더 그래프 밖:** lane 작업이 handle로 직접 쓴다(`ClearRenderTarget`, `UploadRenderTarget`). 게임 lane이 부른 순서대로, 그 틱의 packet보다 먼저 실행된다.

**CPU 값 올리기** `UploadRenderTarget(id, mip, 영역, 행 간격, 값)`의 영역은 층(cube는 면, volume은 깊이)과 사각형이다. 값의 형식은 대상과 같아야 한다. 틀린 영역과 크기는 부른 자리에서 거절한다. 장치 함수는 `Device::UpdateTextureRegion`이다. `TextureRegion2D::layer`가 층이고, render target과 배열, cube, volume을 받는다. view, 깊이, 비디오, MSAA, placed 텍스처는 모든 백엔드가 같은 오류로 거절한다. `CopyTexture`는 mip 0 전체만 옮기므로 쓰지 않는다.

**쓰기의 끝.** 쓴 쪽은 어느 길이든 게임 lane에서 `FinishRenderTargetWrite(id, mip 상태)`를 부른다. mip 상태(`RenderTargetMips`)는 `Rebuild`(다시 만든다, 기본)와 `UpToDate`(쓴 쪽이 이미 만들었다)다. 그래프 안에서 쓴 쪽은 `UpToDate`로 끝낸다. 하는 일은 둘이다.

1. 내용 번호를 올린다(`TextureRenderInfo::contentRevision`). 캐시 하나에서 하나씩 오르는 번호이고 새 판으로 바뀌어도 이어진다. 장면 연결이 packet을 만들 때, 이 대상을 읽는 에셋 머티리얼과 런타임 머티리얼의 `textureContentRevision`에 읽는 대상의 번호 가운데 가장 큰 것을 더해 값 교체로 싣는다. 받아들여지지 않은 packet의 번호는 다음 packet이 다시 싣는다. 바뀐 내용이 없는 프레임에는 머티리얼을 훑지 않고, 있어도 render target을 읽는 머티리얼만 본다. 정수 형식은 빈 텍스처로 보이므로 세지 않는다.
   광원이 읽는 것도 같다. rect light의 소스 텍스처, sky light와 반사 capture의 지정 cube는 desc에 번호를 싣고(`rectSourceTextureRevision`, `cubemapContentRevision`), 번호가 바뀌면 렌더러가 atlas를 다시 채우거나 다시 찍는다. UE는 이 cube에 render target을 받지 않지만 Rocks는 차원이 같으면 받으므로 갱신도 한다.
   잔디 맵은 따라가지 않는다. 지형 머티리얼이 읽는 render target이 바뀌어도 이미 만든 잔디 맵은 그대로이고, `terrain.grass.map.rebuild`로 다시 만든다(UE도 잔디 맵을 다시 만들지 않는다).
2. `autoGenerateMips`이고 `Rebuild`면 mip을 만드는 작업을 lane에 올린다(5.4절).

**순서.** lane 작업은 부른 순서대로 돌고, 그래프의 쓰기는 그 프레임의 packet 안에서 돈다. 그래서 packet보다 먼저 올린 작업은 그 프레임의 그래프 쓰기를 보지 못한다. `ReadRenderTarget`은 바로 올리지 않고 요청을 쌓아 두며, 장면 연결이 그 틱의 `SubmitFrame` 뒤에(`Commit`) 올린다. packet이 거부되면 올리지 않는다. 그 packet의 쓰기는 다음 packet이 다시 싣기 때문이다. packet을 내지 않는 호스트에서는(거부가 이어질 때도) 요청한 뒤 두 번째 캐시 `Update`가 올린다. handle을 놓기 전에는 그 텍스처의 요청을 먼저 올린다.

**장치를 잃으면** 기다리던 쓰기와 읽기는 장치가 준 오류로 끝나고 내용은 사라진다. 자원을 다시 만드는 길은 지금 엔진에 없다.

### 5.4 mip

mip을 만드는 길은 쓴 곳을 따라 둘이다. 셰이더와 경로 고르기는 같다(`GenerateMips.rsf`, `SelectMipGenerationPath`).

| 쓴 곳 | 만드는 함수 | 때 |
| --- | --- | --- |
| 그래프 안 | `AddGenerateMipsPass`(RenderGraph) | 쓴 쪽이 같은 그래프에 이어 넣고 `UpToDate`로 끝낸다. 그 프레임의 뒤 pass가 새 mip을 읽는다 |
| 그래프 밖 | `GenerateRenderTargetMipsOnLane`(RenderBase) | `FinishRenderTargetWrite`가 lane 작업으로 올린다. 올리기와 지우기 뒤, 그 틱의 packet 앞에서 돈다 |

그래프 밖의 mip을 packet에 싣지 않는 까닭은 셋이다(개정 9까지는 실으려 했다). 작업의 순서가 올리기와 저절로 맞고, 그릴 장면이 없는 호스트에서도 되고, 거부된 packet의 요청을 다시 싣는 규칙이 필요 없다.

- **lane 작업의 셰이더.** 렌더 lane 처리기가 `RenderLaneProcessor::EngineResources()`로 자기 `EngineRenderResources`를 내놓는다. 작업은 거기서 셰이더 집합과 도우미 파이프라인 캐시(`UtilityPipelines()`)를 얻는다. 캐시는 집합과 수명이 같고, 셰이더 교체 때 옛 항목을 놓는다. 처리기가 내놓지 않으면 mip을 만들지 않고 Error를 남긴다. 한 대상에서 같은 까닭의 실패가 이어지면 한 번만 알린다. mip마다 읽기와 쓰기의 전이를 직접 내고, 끝나면 텍스처 전체를 셰이더 읽기로 둔다.
- **그래프 pass의 셰이더.** 그래프를 짜는 쪽이 셰이더 집합과 파이프라인 캐시를 준다. compute 경로는 mip마다 compute pass 하나, raster 경로는 mip과 층마다 raster pass 하나다.
- 2D, 2D 배열, volume은 compute나 raster, cube는 raster다. cube 배열은 지원하지 않고, 그런 에셋 타입도 없다.
- 만든 render target에는 늘 그릴 수 있으므로 raster 경로는 늘 된다. compute 경로는 형식과 장치가 받을 때 먼저 고른다.
- `mipsFilter`의 Default와 Bilinear, Trilinear는 정확한 면적 평균이다(`MipGenerationFilter::Average`). 크기가 짝수면 UE의 bilinear 샘플 하나와 같은 값이다. 홀수면 UE는 일부 texel을 빠뜨리고 Rocks는 모두 평균하므로 다르다. Rocks의 값을 기준으로 삼는다.
- `mipsFilter`가 Nearest면 UE처럼 대상 texel 중심에서 가장 가까운 texel 하나를 고른다(`MipGenerationFilter::Nearest`). 축마다 원본의 2x + 1번 texel이다. 원본의 크기가 1이면 0번이다.
- 무게가 0인 texel은 읽지 않는다. 무한대나 NaN인 texel이 상관없는 대상 texel을 망가뜨리지 않는다.
- Plume이 쓰는 UE `ENiagaraMipMapGenerationType`에는 Gaussian 커널 넷(3, 5, 7, 9 texel)이 더 있다. Plume이 PU10에서 `MipGenerationFilter`에 값과 커널을 더한다.
- `WriteTarget`이 `autoGenerateMips`와 `mipsFilter`, 장치 desc를 함께 준다. 그래프 안에서 쓰는 쪽이 pass를 넣을지 이것으로 정한다. `isWritten`은 그 GPU 텍스처에 쓴 적이 있는가다. 거짓이면 내용은 clear 색이라, 값을 읽어 가는 도구가 빈 대상을 가려낸다.

### 5.5 읽어 오기

- `ReadRenderTarget(id, 층, mip) → 번호`가 요청을 쌓고(5.3절의 순서), 결과는 통지 뒤에 `TakeRenderTargetRead(번호)`로 받는다. 결과는 크기, 형식, 행 순서의 byte다.
- 읽는 판은 요청할 때 `WriteTarget`이 주는 판이다. 크기와 형식도 그때 적어 둔다.
- 층은 배열의 층, cube의 면, volume의 깊이 한 장이다. 모든 백엔드가 volume도 한 장만 준다. 전체를 읽으려면 층마다 요청한다. 기록(sim cache)처럼 한 번에 읽는 요청은 쓰는 곳이 생길 때 더한다.
- 장치 함수는 `Device::RequestReadback(대상, mip, 층)`이다. 결과는 그 mip의 폭과 높이에 형식의 texel 크기를 곱한 byte이고 행 사이에 빈 곳이 없다.
- `RenderLane::RequestReadback(텍스처, 표시, mip, 층)`의 요청은 `CancelReadback(번호)`로 놓는다. 캐시의 요청은 `CancelRenderTargetRead(번호)`다. 끝나기 전에 놓으면 끝나는 대로 버린다. World가 연결에서 떨어지면 `RenderTargetScene`이 남은 요청을 모두 놓는다. 캐시를 직접 쓰는 도구는 스스로 놓는다. 종료한 뒤에는 어느 요청이든 `ShuttingDown`이다.
- 아직 끝나지 않은 요청은 `NotReady`, 읽지 못한 요청은 그 오류를 한 번 준다(장치 손실은 `Destroyed`). 가져간 요청은 지워진다. 결과의 크기가 이미지와 다르면 `CorruptData`다. lane이 메모리가 모자라 통지를 버렸으면, 온 결과는 직접 가져오고 결과가 없는 요청은 `OutOfMemory`로 끝낸다. 기다리는 요청이 영원히 남지 않는다.
- 요청 줄은 `RenderTargetReadQueue`다. 실행 중 render target(6장)도 같은 클래스를 쓴다. lane 통지는 `RenderTargetReadbackTag`로 가린다. 에디터의 picking 결과와 섞이지 않는다.
- 변환 함수 `RenderTargetToLinear`가 형식마다 `LinearColor` 배열로 푼다. sRGB는 선형으로 푼다. 없는 채널은 셰이더가 읽는 값과 같이 G와 B가 0, 알파가 1이다. 정수 형식은 받지 않고 원래 byte를 쓰게 한다.

## 6. 실행 중 render target

**값과 GPU 텍스처.** 값은 저장소가, GPU 텍스처는 텍스처 캐시가 갖는다.

- `RuntimeRenderTargetStore`는 World에 매이지 않은 클래스다. `Create(desc) → RuntimeRenderTargetId`, `AddUser`, `Release`, `Reshape`, `Find`가 있다. 마지막 사용자가 놓으면 지운다(UE `ReleaseRenderTarget2D`는 자원만 놓고 객체는 GC가 지운다).
- GPU 텍스처는 `TextureRenderCache`가 갖는다. 저장소를 `AttachStore`로 붙이면 에셋의 render target과 같은 항목이 되고, 5장의 판 규칙, 쓰기, mip, 읽기, 내용 번호를 그대로 따른다. 처음 쓰거나 읽을 때 만든다. 만든 틱에 바로 쓸 수 있다.
- 쓰는 쪽은 저장소의 사용자이기만 하면 되고 캐시에 `Acquire`하지 않아도 된다. 읽는 쪽(머티리얼의 칸)만 캐시의 사용자다. 저장소에서 지워진 render target은 캐시의 사용자가 모두 놓은 뒤의 `Update`가 놓는다. 그때까지 그리던 머티리얼은 마지막 내용으로 그린다. 지워진 번호로 쓰거나 읽으면 `NotFound`다.
- `RuntimeRenderTargetId`는 slot과 저장소 번호다(`RuntimeMaterialId`와 같다). 다른 저장소의 번호는 `NotFound`다. World의 `World/Textures/RenderTargetRef.h`에 있다. 머티리얼 창구(`RenderMaterialScene`)가 받기 때문이다.
- 텍스처 에셋과 실행 중 render target을 함께 받는 인자는 `RenderTargetRef{AssetId 또는 RuntimeRenderTargetId}`다. 5장의 함수는 모두 이것을 받는다.
- `desc`의 샘플러는 부른 쪽이 정한 값이다. 기본값은 UE의 실행 중 render target과 같이 bilinear, 비등방 없음이고, 주소는 2D와 배열이 Wrap, cube와 volume이 늘 Clamp다. 쿠킹한 텍스처 묶음 설정은 실행 중에 찾지 않는다.

**World의 창구.** `RenderTargetScene`이 저장소를 하나 갖고, `RenderSceneSubsystem::RenderTargets()`가 준다. 만들기, 사용자, 모양, 쓰기, 읽기를 에셋과 실행 중 render target에 같은 함수로 한다.

- 화면이 없는 실행(전용 서버)에서는 번호와 값만 있고 GPU 자원이 없다. 만들기, 사용자, 모양은 되고, 쓰기와 읽기는 `Unsupported`다. 기다려도 되지 않으므로 `NotReady`가 아니다.
- 연결을 떼면 GPU의 내용과 끝나지 않은 읽기가 없어지고 번호와 값은 남는다. 다시 붙으면 clear 색에서 다시 시작한다. 읽는 쪽이 붙잡아 텍스처가 남아 있어도 같다.
- World 없이 도는 도구는 저장소를 스스로 만들어 캐시에 붙이고 캐시의 함수를 직접 부른다.

**런타임 머티리얼.** `RuntimeMaterialTexture`에 `renderTarget` 칸을 더한다. 삽입 텍스처(`lane`)는 handle을 직접 담아서, 크기를 바꾸면 부른 쪽이 다시 넣어야 한다. 번호로 담으면 캐시가 새 handle을 찾는다.

- 머티리얼의 값은 저장소의 사용자다(UE의 MID도 텍스처를 붙잡는다). 만든 쪽은 머티리얼에 넣은 뒤 자기 몫을 놓아도 된다. `RuntimeMaterialStore`는 사용자를 셀 저장소를 만들 때 받는다. 받지 않은 저장소나 다른 저장소의 번호를 넣으면 `NotFound`다.
- 창구는 `RenderMaterialScene::SetRenderTarget`과 `GetRenderTarget`이다.
- 새 판으로 바뀌면 `PublishNext`가 그 번호를 알리고, 머티리얼의 사본이 새 handle과 크기로 다시 만들어진다. 셰이더와 다른 차원이거나 정수 형식이면 에셋처럼 앞 텍스처가 남고 Error를 남긴다. 모양을 바꾸어 정수 형식이 되면 부모의 텍스처로 돌아가고, 다시 바꾸면 돌아온다.
- 컴포넌트의 텍스처 필드(rect light의 소스 등)는 에셋만 받는다. 실행 중 render target은 저장되지 않기 때문이다. UI 브러시는 6.1절이다.

### 6.1 UI 브러시

UI의 에셋 브러시(`UiAssetBrushes`)가 render target을 텍스처처럼 그린다(UE는 `FSlateBrush`에 `UTextureRenderTarget2D`를 넣는다).

- **받는 것.** `RenderTargetTexture2D` 에셋과 실행 중 render target이다. 실행 중 render target은 `UiAssetKeyOf(RuntimeRenderTargetId)`로 키를 만들어 에셋처럼 쓴다(`image->SetAssetBrush(ui::UiAssetKeyOf(id))`). 키는 번호를 그대로 담은 값이라 저장하지 않는다. 매니페스트에 같은 id가 있으면 에셋이 먼저다.
- 배열, cube, volume과 정수 형식은 `InvalidArgument`다. 모양을 바꾸어 정수 형식이 되면 그 브러시는 실패로 바뀌고 Warning을 남긴다. 그 텍스처를 읽는 머티리얼 브러시도 함께 실패한다. 읽을 수 있는 형식으로 돌리면 둘 다 돌아온다.
- **다시 저장한 에셋.** 실패한 텍스처와 머티리얼도 캐시가 새 텍스처나 새 판을 내면 다시 판정한다. 머티리얼은 새 판으로 다시 만들어 UI id가 바뀐다. 새 판의 텍스처가 모두 올라갈 때까지 옛 판을 보이므로 비는 프레임이 없다. 이미 만든 동적 머티리얼은 옛 판으로 남고, 그 텍스처는 마지막 lease까지 산다. 이 규칙은 [RocksStrata 49장](../RocksStrata/README.ko.md)의 새 판 따라가기와 한 구현이다. GPU에 올리지 않는 텍스처로 다시 저장하면 `Unsupported`로 실패한다.
- **수명.** 브러시는 저장소의 사용자가 되지 않는다. 만든 쪽이 갖고 있는 동안 쓰고 모양을 바꾼다. 놓으면 이미 그리던 브러시만 마지막 내용을 그린다. 저장소를 캐시에 붙이기 전에 잡은 키는 `NotFound`로 실패하고 lease가 모두 풀릴 때까지 그대로다.
- **크기를 바꾸면** UI 텍스처 번호는 그대로이고 그 번호가 가리키는 GPU 텍스처와 크기만 바뀐다(`LaneUiRenderer::UpdateExternalTexture`). 번호를 담아 둔 요소, 동적 머티리얼, 그리기 목록을 다시 만들지 않아도 된다. 모양(크기나 형식)이 바뀌면 `Revision`이 올라 배치를 다시 잰다. 보통 텍스처의 새 판도 같은 길로 따라간다.
- **내용이 바뀌면**(`contentRevision`) `NoteTextureContentChanged`로 알린다. 그 텍스처를 그리는 창, 보관 표면, 월드 위젯만 다시 그린다. 배치는 다시 재지 않는다. 머티리얼로 그린 상자의 명령에는 텍스처가 없으므로 머티리얼이 읽는 텍스처의 번호도 함께 본다(`UiRenderer::MaterialContentRevision`, `DrawsChangedContent`).
- **같은 프레임의 읽기.** 게임 화면의 UI는 장면과 같은 그래프에서 그려진다. UI는 바깥 텍스처를 선언 없이 읽어 왔는데, 그 그래프가 그 텍스처를 쓰면 상태 전이가 빠진다. 그래서 UI pass는 이 그래프에 이미 들어온 텍스처(`RenderGraph::FindImportedTexture`)를 읽기로 선언한다. 명령의 텍스처와 머티리얼의 텍스처가 모두 그렇다. 자기가 그리는 대상은 뺀다. 월드 위젯은 장면보다 먼저 따로 그려지므로 앞 프레임의 내용이 보인다.
- **순서.** 옛 GPU 텍스처는 장면 연결이 놓는다. 그때는 UI의 새 handle을 실은 작업이 아직 없을 수 있지만, 놓기와 갱신이 모두 lane의 줄에 서고 UI 프레임은 갱신 뒤에 기록되므로 놓은 텍스처를 그리지 않는다.
- **장면 연결이 없는 호스트**(UiDemo의 갤러리, Sandbox의 HUD만 그리는 실행)는 `TextureRenderCache::Update` 뒤에 `PublishNext`를, `UiAssetBrushes::Update` 뒤에 `ReleaseRetired`를 부른다. 만들고 있는 새 판이 있으면 쉬지 않는다.
- 머티리얼이 아닌 이미지는 UI 셰이더의 샘플러로 읽는다. render target의 샘플러 설정은 따르지 않는다. 다른 텍스처 브러시와 같다.
