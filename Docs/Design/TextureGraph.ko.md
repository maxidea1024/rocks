# 텍스처 그래프(Texture Graph) 설계

에디터 안에서 노드를 이어 텍스처를 만드는 도구의 기준이다. 그래프는 에셋이고, 결과는 보통의 `Texture2D` 에셋으로 내보낸다. 노드 그래프의 문서와 화면은 [NodeGraph](NodeGraph/README.ko.md)가, 셸 계약은 [Rocks Strata](RocksStrata/README.ko.md)가, 텍스처 설정과 빌드는 [AssetSystem](AssetSystem/README.ko.md) 12장이 정한다.

상태: 개정 1(2026-12-30 — 첫 판, 사용자 지시 "언리얼의 텍스쳐그래프 즉 텍스쳐 생성기를 에디터내에 추가해야함", "언리얼에 있는거외에 유용하다고 판단되는거 기능추가").

## 1. 범위

UE의 Texture Graph(`Engine/Plugins/TextureGraph`)는 노드를 이어 그림을 만들고 텍스처로 내보내는 편집기다. Rocks는 같은 일을 하되 Substance Designer에서 자주 쓰는 노드를 더한다.

| 기능 | Rocks |
|---|---|
| 입력, 생성, 수식, 조정, 필터, 채널 노드 | 있다(5장) |
| Tile Sampler, Cells, Histogram Scan, Auto Levels, Gradient Map, Posterize, Normal Blend, Ambient Occlusion, Curvature, Distance, Slope Blur, Directional Warp, Swirl, Mirror, Make Seamless | 있다(Substance식 추가) |
| 노드마다 결과 그림, 큰 미리보기, 이어 보기 | 있다(7.3절) |
| 텍스처 내보내기와 다시 내보내기 | 있다(7.4절) |
| 메시와 머티리얼을 입력으로 굽기 | 없다 |
| 다른 그래프를 노드로 부르기, 그래프 인스턴스 | 없다 |
| 3D 미리보기 | 없다. 결과 텍스처를 머티리얼에 이어 본다 |
| 게임 실행 중 계산 | 없다. 게임은 내보낸 텍스처만 쓴다 |

## 2. 결정

- **TGD1 결과는 보통 텍스처다.** 그래프는 게임에 실리지 않는다. 그래서 스트리밍, 압축, 가상 텍스처가 다른 텍스처와 같게 동작한다.
- **TGD2 CPU에서 계산한다.** 결과가 GPU와 드라이버에 따라 달라지지 않고, 창이나 장치 없이 시험한다. 행을 worker에 나눠 계산하고, 미리보기는 작은 크기로 계산해 빠르게 보인다.
- **TGD3 좌표와 길이는 그림 크기에 대한 비율이다.** 작은 미리보기와 큰 결과가 같은 모양이다. 예외는 6.1절에 적는다.
- **TGD4 그림 밖은 반대쪽 끝이다.** 생성 노드와 필터가 모두 이음매 없는 결과를 낸다.
- **TGD5 화소는 선형 RGBA float이다.** sRGB 변환은 읽을 때와 내보낼 때만 한다.
- **TGD6 값은 노드에서 고친다.** 모든 설정이 입력 핀의 값이라 따로 세부 설정 탭을 두지 않는다. 숫자 설정은 값이 하나인 노드(Float, Color)를 이어 함께 쓸 수도 있다.
- **TGD7 자기 노드 그래프 도메인을 둔다.** 도메인 이름은 `Texture`다. 화면, 되돌리기, 복사와 붙여넣기, 접기, 재경유는 NodeGraph와 GraphView의 것을 그대로 쓴다.

## 3. 에셋

`Runtime/TextureGraph`의 `TextureGraph`가 문서(`GraphDocument`)와 배치(`GraphDocumentLayout`)를 쥔다. 둘 다 EditorOnly라 쿠킹한 패키지에는 내용이 없다. 모듈은 에셋 타입 모듈 목록(`AssetTypeModules`)에 있다.

제한: `Texture` 노드가 고른 텍스처는 문서 안의 id다. 에셋 참조가 아니므로 의존 색인이 모른다. 그 텍스처를 지울 때 이 그래프는 경고에 나오지 않고, 그래프를 열면 그 노드에 "읽을 수 없다"는 표시가 뜬다.

## 4. 도메인

### 4.1 핀 형식

| 형식 | 뜻 |
|---|---|
| Image | 선형 RGBA 그림. 잇지 않으면 핀의 색으로 채운 그림이다. Float와 Color 출력도 받는다 |
| Float, Color | 값 하나. 그림은 받지 않는다 |
| Vector2, Integer, Enum, Text, Texture | 노드의 설정. 이을 수 없다 |

한 입력에는 하나만 잇는다. 새로 이으면 앞의 것을 바꾼다. 돌아오는 연결은 막는다.

### 4.2 노드 등록

노드는 표 하나(`TextureNodeTypes`)에 있다. 이름, 분류, 찾는 말, 핀, 기본값, 값의 범위가 모두 이 표에 있고 등록, 메뉴, 계산이 같은 표를 읽는다. 문서에 저장되는 노드 종류 이름과 핀 key는 바꾸지 않는다.

### 4.3 핀 값

값은 `TexturePinValue` struct의 Record 바이트로 문서에 들어간다. 노드의 기본값과 같은 값은 저장하지 않아도 된다. 범위 밖의 수와 유한하지 않은 수는 받지 않고 까닭을 보인다.

## 5. 노드

모두 46종이다. 이름은 화면의 이름이다.

### 5.1 입력

Texture(텍스처 에셋), Float, Color.

### 5.2 생성

| 노드 | 하는 일 |
|---|---|
| Noise | Perlin, Value, Worley 프랙털 잡음 |
| Shape | 원, 사각형, 다각형, 고리 |
| Gradient | 가로, 세로, 방사, 각도 |
| Checker | 두 색 바둑판 |
| Bricks | 벽돌 벽. Random 출력은 벽돌마다 다른 값이다 |
| Tile Sampler | 무늬를 격자에 되풀이하며 크기, 회전, 자리, 값을 무작위로 바꾼다. Random 출력은 칸마다 다른 값이다 |
| Cells | 흩은 점 둘레의 세포. Distance, Edge, Random 출력이 있다 |

무작위 값은 `Seed`와 칸 번호로 정하므로 같은 문서는 언제나 같은 그림이다.

### 5.3 수식

Add, Subtract, Multiply, Divide, Min, Max, Power, Lerp. 색은 채널마다 계산하고 알파는 첫 입력의 것이다. 0으로 나누면 0이다.

### 5.4 조정

Brightness / Contrast, Hue / Saturation / Value, Levels, Invert, Grayscale, Threshold, Histogram Scan, Auto Levels, Gradient Map, Posterize.

### 5.5 섞기, 필터, 채널, 출력

- 섞기: Blend(방식 10개, 마스크와 불투명도), Normal Blend(세부 노멀의 기울기를 더한다).
- 높이에서 만들기: Normal From Height, Ambient Occlusion, Curvature.
- 흐림과 가장자리: Blur, Distance, Edge Detect, Slope Blur.
- 옮기기: Warp, Directional Warp, Swirl, Transform, Mirror, Make Seamless.
- 채널: Split Channels, Combine Channels(ORM 묶기).
- Output: 내보낼 그림 하나다. 이름, 쓰임, 폭, 높이를 정한다. 한 그래프에 여럿 둘 수 있다.

## 6. 계산

### 6.1 `TextureGraphEvaluator`

문서를 열고(`Open`) 노드 하나의 출력 하나를 원하는 크기로 계산한다(`Evaluate`). 접힌 노드와 재경유는 펴서 본다. 필요한 노드만 입력부터 차례로 계산하고 다 쓴 중간 그림은 바로 놓는다. 값이 하나인 그림은 1x1로 다뤄 화소마다 계산하지 않는다.

`Sign`은 노드의 그림을 정하는 것(그 노드와 입력 쪽 모든 노드의 종류, 값, 연결)의 지문이다. 미리보기는 지문이 같으면 다시 계산하지 않는다. 텍스처 에셋의 내용은 지문에 없으므로 읽는 쪽이 바뀜을 따로 본다(7.3절).

크기에 따라 결과가 조금 달라지는 노드는 화소 하나보다 가는 무늬를 만드는 노드(높은 옥타브의 Noise 등)와 화소 수를 바탕으로 표본을 고르는 필터다.

### 6.2 출력 형식

| 쓰임 | 원본 | 압축 설정 | sRGB |
|---|---|---|---|
| Color | RGBA8 | Default | 켬 |
| Linear Mask | RGBA8 | Masks | 끔 |
| Normal Map | RGBA8 | NormalMap | 끔 |
| Grayscale | 한 채널 | Grayscale | 끔 |
| HDR | RGBA16F | HDR | 끔 |

폭과 높이는 64부터 4096까지 2의 거듭제곱이다. 원본에는 mip 0만 두고 나머지는 텍스처 빌드가 만든다.

### 6.3 문제

문서의 문제는 종류와 노드로 알린다(`TextureGraphProblem`). 돌아오는 연결, 모르는 노드, 읽을 수 없는 값, 값 하나를 받는 핀에 그림을 이음, 읽을 수 없는 텍스처, 비었거나 겹치는 출력 이름이 있다. 편집기는 그 노드에 오류 표시를 하고 까닭을 미리보기에 적는다.

## 7. 편집기

`Editor/EditorTextureGraph` 모듈이다. 에셋 브라우저의 Texture 분류에서 Texture Graph를 만들고, 두 번 누르면 창이 열린다. 새 그래프에는 Output 노드 하나가 있다.

### 7.1 창

왼쪽 위 Preview, 왼쪽 아래 Palette, 가운데 Graph 탭이다. 툴바는 다음과 같다.

| 명령 | 하는 일 |
|---|---|
| Export Textures | 모든 출력을 텍스처 에셋으로 만들거나 갱신한다 |
| Tile Preview | 큰 그림을 가로세로로 두 번씩 이어 이음매를 보인다 |
| Home | 출력 노드로 간다 |
| Auto Arrange, Wires | GraphView의 정렬과 연결선 모양이다 |

### 7.2 색

핀은 값 형식마다, 노드 제목은 분류마다 색이 다르다.

### 7.3 미리보기

- Float와 Color를 뺀 모든 노드가 96픽셀 그림을 보인다. 새 노드는 편 채 만들고, 제목의 화살표로 접는다. 128x128로 계산한다.
- 큰 그림은 눈 단추로 고정한 노드다. 없으면 고른 노드, 그것도 없으면 첫 Output 노드다. 긴 변을 512로 계산하고, Output 노드면 텍스처의 비율로 보인다.
- 화면에 보이는 노드만, 한 프레임에 약 8ms씩 계산한다. 노드 하나를 계산하는 도중에는 멈추지 않으므로 무거운 노드는 그보다 걸릴 수 있다.
- 지문이 바뀐 노드만 다시 계산한다. 노드를 옮기는 편집은 계산하지 않는다.
- Texture 노드는 열린 세션에서 읽으므로 저장하지 않은 편집도 보인다. 닫힌 텍스처는 잠깐 열었다 닫고, 1024보다 크면 줄여서 쥔다. 색인이나 그 패키지가 바뀌면 다시 읽는다.
- 알파는 보이지 않는다. 알파를 보려면 Split Channels를 쓴다.
- 계산하지 못하면 경고 그림을 보이고 까닭을 툴팁과 제목 줄에 적는다.

### 7.4 내보내기

출력마다 `<그래프 폴더>/<그래프 이름>_<출력 이름>` `Texture2D`를 만든다.

1. 모든 그림을 먼저 계산한다. 그래프에 문제가 있으면 아무 에셋도 건드리지 않는다.
2. 이미 있는 텍스처는 원본, 압축 설정, sRGB만 바꾼다. 에셋 id가 그대로라 머티리얼의 참조가 이어진다. 바꾼 것 전부가 실행 취소 한 번이고, 저장은 사용자가 한다.
3. 없는 텍스처는 새로 만들어 저장한다. 만들기는 되돌리기에 들지 않는다(다른 에셋 만들기와 같다).
4. 같은 이름의 에셋이 `Texture2D`가 아니거나 파일에서 임포트한 텍스처면 내보내기를 거부한다. 임포트한 텍스처를 바꾸면 다음 재임포트가 결과를 지우기 때문이다.

결과와 실패는 셸 알림으로 보인다.

## 8. 남은 일

- 다른 그래프를 노드로 부르기, 그래프의 매개변수.
- 메시의 노멀과 가림을 굽는 입력.
- 텍스처 참조를 의존 색인에 올리기.

### 8.1 UE 편집기와 다른 점

UE 5.8의 `TG_Editor`와 견준 결과다. 그래프 화면 자체의 차이는 [NodeGraph](NodeGraph/README.ko.md) 11.4절이 다룬다.

| 코드 | UE | Rocks의 지금 |
|---|---|---|
| TGE1 | 창의 배치: 왼쪽에 Palette와 Details·Parameters, 가운데 Graph, 오른쪽에 Node Preview·Histogram과 3D Preview·Settings(`TG_Editor.cpp:280–328`) | 미리보기가 왼쪽에 있고 오른쪽 열이 없다 |
| TGE2 | Details 탭에서 고른 노드의 설정을 고친다 | 탭이 없다. 노드에서만 고친다(TGD6) |
| TGE3 | Parameters, Find Results, Errors 탭 | 탭이 없다 |
| TGE4 | 입력 노드와 상수를 서로 바꾸는 메뉴 | 없다 |
| TGE5 | 3D 미리보기를 렌더러로 그리고 Settings에서 빛을 고친다 | CPU로 그린 간단한 빛이다 |
| TGE6 | Array, Array Grid, String, Texture Path, Erode, Dilate, Premultiply 노드 | 없다 |
| TGE7 | 그래프 인스턴스 | 없다 |
| TGE8 | 툴바에서 탭을 여닫는 메뉴 | 없다 |

차례는 TGE1, TGE2, TGE3, TGE8이 먼저다. 창을 열면 바로 보이는 차이이고 계산을 바꾸지 않는다. TGE2에서 TGD6을 고친다. 노드에서 고치는 것은 그대로 두고 Details에서도 고칠 수 있게 한다.

## 9. 시험

| 자리 | 보는 것 |
|---|---|
| `Runtime/TextureGraph/Tests` | 타입 등록과 새 에셋의 빈 문서 |
| `Developer/TextureGraphTools/Tests` | 등록과 연결 규칙, 핀 값, 노드마다의 결과, 이음매, 순서와 재경유, 문제 보고, 출력 형식, worker를 써도 같은 결과, 지문 |
| `Editor/EditorTextureGraph/Tests` | 만들기, 등록 되감기, 창의 탭과 명령, 바뀐 미리보기만 계산, 고정, 텍스처 노드, 내보내기의 만들기와 갱신과 거부와 되돌리기, 텍스처 읽기 |

셸 self-test(`RocksStrata`)는 새 그래프를 만들어 창을 열고 명령과 미리보기를 돌린 뒤 `TextureGraphWindow.ppm`을 남긴다.
