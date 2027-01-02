# 텍스처 그래프(Texture Graph) 설계

에디터 안에서 노드를 이어 텍스처를 만드는 도구의 기준이다. 그래프는 에셋이고, 결과는 보통의 `Texture2D` 에셋으로 내보낸다. 노드 그래프의 문서와 화면은 [NodeGraph](NodeGraph/README.ko.md)가, 셸 계약은 [Rocks Strata](RocksStrata/README.ko.md)가, 텍스처 설정과 빌드는 [AssetSystem](AssetSystem/README.ko.md) 12장이 정한다.

상태: 개정 1(2026-12-30 — 첫 판, 사용자 지시 "언리얼의 텍스쳐그래프 즉 텍스쳐 생성기를 에디터내에 추가해야함", "언리얼에 있는거외에 유용하다고 판단되는거 기능추가"), 개정 2(2026-12-31 — GPU 계산, 빠진 노드, 다른 그래프와 머티리얼을 쓰는 노드, 3D 미리보기와 내보내기 창. 사용자 지적 "올라온거 보니까 작업이 덜된것 같던데? 언리얼은 안에 쉐이더도 많던데").

## 1. 범위

UE의 Texture Graph(`Engine/Plugins/TextureGraph`)는 노드를 이어 그림을 만들고 텍스처로 내보내는 편집기다. Rocks는 같은 일을 하되 Substance Designer에서 자주 쓰는 노드를 더한다.

| 기능 | Rocks |
|---|---|
| 입력, 생성, 수식, 조정, 필터, 채널 노드 | 있다(5장) |
| Tile Sampler, Cells, Histogram Scan, Auto Levels, Gradient Map, Posterize, Normal Blend, Ambient Occlusion, Curvature, Distance, Slope Blur, Directional Warp, Swirl, Mirror, Make Seamless | 있다(Substance식 추가) |
| 노드마다 결과 그림, 큰 미리보기, 이어 보기 | 있다(7.3절) |
| 텍스처 내보내기와 다시 내보내기 | 있다(7.4절) |
| GPU 계산 | 있다. 모든 노드에 셰이더가 있다(6.4절) |
| 다른 그래프를 노드로 부르기 | 있다(5.7절) |
| 머티리얼과 머티리얼 함수를 텍스처로 굽기 | 있다(5.8절) |
| 3D 미리보기, 히스토그램, 채널 보기, 확대, 자동 갱신 끄기 | 있다(7.3절) |
| 메시의 노멀과 가림을 굽기 | 없다 |
| 그래프 인스턴스 | 없다. 값만 다른 결과는 그 그래프를 노드로 부르는 그래프를 만들어 얻는다 |
| 게임 실행 중 계산 | 없다. 게임은 내보낸 텍스처만 쓴다 |

## 2. 결정

- **TGD1 결과는 보통 텍스처다.** 그래프는 게임에 실리지 않는다. 그래서 스트리밍, 압축, 가상 텍스처가 다른 텍스처와 같게 동작한다.
- **TGD2 GPU로 계산하고 CPU 계산을 기준으로 둔다.** 노드마다 셰이더와 CPU 계산이 둘 다 있고 같은 설정(`TextureNodeSettings`)을 읽는다. 편집기는 GPU로 계산한다. 장치나 셰이더가 없거나 실패하면 CPU로 계산하므로 같은 그림이 나온다. CPU 계산은 창과 장치 없이 시험하는 기준이고, 셸 self-test가 모든 노드를 둘로 계산해 견준다.
- **TGD3 좌표와 길이는 그림 크기에 대한 비율이다.** 작은 미리보기와 큰 결과가 같은 모양이다. 예외는 6.1절에 적는다.
- **TGD4 그림 밖은 반대쪽 끝이다.** 생성 노드와 필터가 모두 이음매 없는 결과를 낸다.
- **TGD5 화소는 선형 RGBA float이다.** sRGB 변환은 읽을 때와 내보낼 때만 한다.
- **TGD6 값은 노드에서 고친다.** 모든 설정이 입력 핀의 값이라 따로 세부 설정 탭을 두지 않는다. 숫자 설정은 값이 하나인 노드(Float, Color)를 이어 함께 쓸 수도 있다.
- **TGD7 자기 노드 그래프 도메인을 둔다.** 도메인 이름은 `Texture`다. 화면, 되돌리기, 복사와 붙여넣기, 접기, 재경유는 NodeGraph와 GraphView의 것을 그대로 쓴다.

## 3. 에셋

모든 모듈은 엔진 플러그인 `Engine/Plugins/Editor/TextureGraph`에 있다(10장). 모듈 `TextureGraph`의 같은 이름 에셋이 문서(`GraphDocument`)와 배치(`GraphDocumentLayout`)를 쥔다. 둘 다 EditorOnly라 쿠킹한 패키지에는 내용이 없다. 켜진 플러그인의 Runtime 모듈이라 에셋 세션이 시작한다.

제한: `Texture` 노드가 고른 텍스처는 문서 안의 id다. 에셋 참조가 아니므로 의존 색인이 모른다. 부르는 그래프와 머티리얼도 같다. 그 에셋을 지울 때 이 그래프는 경고에 나오지 않고, 그래프를 열면 그 노드에 "읽을 수 없다"는 표시가 뜬다.

## 4. 도메인

### 4.1 핀 형식

| 형식 | 뜻 |
|---|---|
| Image | 선형 RGBA 그림. 잇지 않으면 핀의 색으로 채운 그림이다. Float와 Color 출력도 받는다 |
| Float, Color | 값 하나. 그림은 받지 않는다 |
| Vector2, Integer, Enum, Text, Texture, TextureGraph, Material, MaterialFunction | 노드의 설정. 이을 수 없다 |
| Settings | Output Settings 노드의 묶음. Output 노드의 Settings만 받는다 |

한 입력에는 하나만 잇는다. 새로 이으면 앞의 것을 바꾼다. 돌아오는 연결은 막는다.

### 4.2 노드 등록

노드는 표 하나(`TextureNodeTypes`)에 있다. 이름, 분류, 찾는 말, 핀, 기본값, 값의 범위가 모두 이 표에 있고 등록, 메뉴, 계산이 같은 표를 읽는다. 문서에 저장되는 노드 종류 이름과 핀 key는 바꾸지 않는다.

### 4.3 핀 값

값은 `TexturePinValue` struct의 Record 바이트로 문서에 들어간다. 노드의 기본값과 같은 값은 저장하지 않아도 된다. 범위 밖의 수와 유한하지 않은 수는 받지 않고 까닭을 보인다.

## 5. 노드

모두 76종이다. 이름은 화면의 이름이다.

### 5.1 입력

Texture(텍스처 에셋), Float, Color, Vector, Input Image, Input Float, Input Color(5.7절), Texture Graph(5.7절), Material과 Material Function(5.8절).

### 5.2 생성

| 노드 | 하는 일 |
|---|---|
| Noise | Perlin, Value, Worley 프랙털 잡음 |
| Shape | 원, 사각형, 삼각형, 오각형, 육각형, 다각형, 고리, 선분 |
| Gradient | 가로, 세로, 방사, 각도 |
| Checker | 두 색 바둑판 |
| Bricks | 벽돌 벽. Random 출력은 벽돌마다 다른 값이다 |
| Tile Sampler | 무늬를 격자에 되풀이하며 크기, 회전, 자리, 값을 무작위로 바꾼다. Random 출력은 칸마다 다른 값이다 |
| Cells | 흩은 점 둘레의 세포. Distance, Edge, Random 출력이 있다 |

무작위 값은 `Seed`와 칸 번호로 정하므로 같은 문서는 언제나 같은 그림이다.

### 5.3 수식

- 둘 이상을 셈하기: Add, Subtract, Multiply, Divide, Min, Max, Power, Lerp, Multiply Add, Dot, Cross.
- 하나를 바꾸기: Abs, Ceil, Floor, Round, Square, Cube, Square Root, Cube Root, Exp, Log, Log 2, Log 10, Clamp, Smooth Step, Trigonometry(Sin, Cos, Tan과 그 역함수).
- If Then Else: A와 B를 견줘 Then이나 Else를 고른다. 채널마다 고르거나 밝기로 한꺼번에 고른다.

색은 채널마다 계산하고 알파는 첫 입력의 것이다(If Then Else는 고른 쪽의 것). 0으로 나누면 0이고, 0 아래의 제곱근과 로그도 유한한 값이다.

### 5.4 조정

Brightness / Contrast, Hue / Saturation / Value, Levels, Invert, Grayscale, Threshold, Histogram Scan, Auto Levels, Gradient Map, Posterize, RGB to HSV, HSV to RGB, Material ID Mask(고른 색의 자리만 흰색).

### 5.5 섞기, 필터, 채널, 출력

- 섞기: Blend(방식 10개, 마스크와 불투명도), Normal Blend(세부 노멀의 기울기를 더한다).
- 높이에서 만들기: Normal From Height, Ambient Occlusion, Curvature.
- 흐림과 가장자리: Blur(고른 흐림, 한 방향, 방사형), Distance, Edge Detect, Slope Blur.
- 옮기기: Warp, Directional Warp, Swirl, Transform, Mirror, Make Seamless.
- 채널: Split Channels, Combine Channels(ORM 묶기).
- Output: 내보낼 그림 하나다. 이름, 쓰임, 폭, 높이를 정한다. 한 그래프에 여럿 둘 수 있다.
- Output Settings: 쓰임, 폭, 높이를 여러 Output이 함께 쓴다. 이으면 Output에 적은 값 대신 쓴다. 이름은 Output마다 따로다.

### 5.6 셰이더가 없는 노드

Texture, Material, Material Function은 CPU가 읽은 그림을 GPU에 올린다. 나머지 노드는 5장의 순서대로 셰이더 하나나 여럿으로 계산한다(6.4절).

### 5.7 다른 그래프를 부르는 노드

Texture Graph 노드는 고른 그래프의 Input 노드를 입력 핀으로, Output 노드를 출력 핀으로 보인다. Input Image, Input Float, Input Color는 이름과 기본값을 정한다. 그 그래프만 열었거나 부르는 쪽이 핀을 비워 두면 기본값을 쓴다.

- 핀 이름과 기본값은 노드의 속성(`TextureGraphCallProperties`)에 사본으로 둔다. 그래서 부르는 그래프가 없어져도 연결이 남는다. 그래프를 고르면 같은 되돌리기 안에서 핀을 맞추고, 열린 편집기는 그 그래프가 바뀌면 다시 맞춘다.
- 계산할 때 부르는 그래프의 노드를 그 자리에 편다(`TextureGraphExpand`). 자기 자신을 부르거나 편 노드가 너무 많으면 문제로 알린다.

### 5.8 머티리얼을 굽는 노드

Material은 머티리얼이나 머티리얼 인스턴스의 속성 하나(Base Color, Metallic, Specular, Roughness, Normal, Ambient Occlusion, Emissive Color, Opacity, Opacity Mask, Anisotropy, Tangent, Subsurface Color)를, Material Function은 함수의 출력 하나를 평평한 정사각형에 그린 그림이다.

- 셸의 머티리얼 노드 그림과 같은 길이다. `FindMaterialAttributeSource`가 그 속성을 정하는 자리(결과 노드의 핀, 속성 집합, 표면)를 찾고, 그 값만 색으로 번역해 UI 머티리얼로 그린 뒤 읽는다(`EditorMaterial`의 `MaterialBakery`). 잇지 않은 속성은 그리지 않고 핀에 적은 값을 쓴다.
- Normal과 Tangent는 0–1로 담아 노멀 맵과 같다.
- 셰이더를 컴파일하는 동안은 준비되지 않았다고 알린다. 미리보기는 앞 그림을 두고, 내보내기는 기다렸다가 저절로 이어 한다.
- 미리보기는 512로 한 번 구워 함께 쓰고, 내보내기는 결과의 크기로 굽는다. 저장하지 않은 머티리얼의 편집도 보인다.
- 월드 위치나 카메라처럼 놓인 자리가 있어야 정해지는 값과, UI가 그리지 못하는 값(2D가 아닌 텍스처, 파라미터 모음)은 구울 수 없다. 까닭은 편집기 로그와 노드의 표시에 남는다.

## 6. 계산

### 6.1 `TextureGraphEvaluator`

문서를 열고(`Open`) 노드 하나의 출력 하나를 원하는 크기로 계산한다(`Evaluate`). 접힌 노드와 재경유는 펴서 본다. 필요한 노드만 입력부터 차례로 계산하고 다 쓴 중간 그림은 바로 놓는다. 값이 하나인 그림은 1x1로 다뤄 화소마다 계산하지 않는다.

부르는 노드(5.7절)는 열 때 그 그래프의 노드로 바꿔 놓으므로 그 뒤의 계산은 한 그래프와 같다.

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

문서의 문제는 종류와 노드로 알린다(`TextureGraphProblem`). 돌아오는 연결, 모르는 노드, 읽을 수 없는 값, 값 하나를 받는 핀에 그림을 이음, 읽을 수 없는 텍스처와 그래프, 구울 수 없거나 굽는 중인 머티리얼, 자기 자신을 부르는 그래프, 비었거나 겹치는 출력 이름이 있다. 편집기는 그 노드에 오류 표시를 하고 까닭을 미리보기에 적는다.

### 6.4 GPU 계산

`TextureGraphEvaluator::Record`가 노드 하나의 그림을 만드는 계산의 목록(`TextureGraphProgram`)을 적는다. 목록은 문서를 가리키지 않아 렌더 스레드로 넘길 수 있다. `TextureGraphGpu`가 그것을 실행한다.

- 셰이더는 플러그인의 `Shaders` 폴더에 있다(가상 경로 `/Plugin/TextureGraph`). `TextureGraphNode.rsf` 하나가 커널 번호(`TextureShaderKernel`)마다 다른 셰이더가 되고, 노드의 셈은 분류마다 나눈 `.rsh`에 있다.
- 계산은 RGBA32F로 하고, 앞 계산의 그림을 읽어 차례로 그린다. Auto Levels처럼 그림 전체를 보는 노드와 Distance처럼 여러 번 도는 노드는 계산 여럿이 된다.
- 편집기는 `TextureGraphGpuQueue`에 맡기고 다음 프레임에 결과를 받는다. 그동안 화면은 멈추지 않고 앞 그림을 보인다. 내보내기는 끝날 때까지 기다린다.
- 색 하나로 정해지는 결과는 맡기지 않고 바로 계산한다.
- 셰이더를 지원하지 않는 장치면 그 뒤로 묻지 않고 CPU로 계산한다.

두 계산의 차이는 화소마다 정한 범위 안이어야 한다. 노드에 값을 더하거나 고칠 때는 CPU 계산, 셰이더, 비교 목록(`TextureGraphCases`)을 함께 고친다.

까닭의 문구는 종류마다 `Loc` 상수 하나다(`TextureGraphProblemText`, 키 `TextureGraph.Problem.*`). 미리보기와 알림은 이것을 `Text`로 보여 에디터 언어를 따르고, 로그는 영어 원문을 쓴다.

## 7. 편집기

`EditorTextureGraph` 모듈이다. 에셋 브라우저의 Texture 분류에서 Texture Graph를 만들고, 두 번 누르면 창이 열린다. 새 그래프에는 Output 노드 하나가 있다.

### 7.1 창

왼쪽에 Palette, 가운데에 Graph, 오른쪽 위에 Node Preview와 Node Histogram, 오른쪽 아래에 3D Preview 탭이다(UE `FTG_Editor::InitEditor`). Palette와 Graph의 탭 줄은 숨긴다. UE는 Node Preview의 탭 줄도 숨기지만, 그러면 뒤의 Node Histogram이 보이지 않아 여기서는 보인다. 툴바는 다음과 같다.

| 명령 | 하는 일 |
|---|---|
| Export Textures | 출력을 고르는 창을 열고, 고른 출력을 텍스처 에셋으로 만들거나 갱신한다 |
| Tile Preview | 큰 그림을 가로세로로 두 번씩 이어 이음매를 보인다 |
| Channels | 큰 그림에서 색 전체나 빨강, 초록, 파랑, 알파 하나를 본다 |
| Auto Update | 끄면 그래프를 고쳐도 그림을 두었다가 Update를 누를 때 계산한다. 느린 그래프를 고칠 때 쓴다 |
| Update | 지금의 그래프로 모두 다시 본다 |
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
- 큰 그림은 휠로 32배까지 확대하고 끌어서 옮긴다. 두 번 누르면 처음으로 돌아간다. 알파는 Channels에서 고르면 회색으로 보인다.
- Histogram 탭은 큰 그림의 빨강, 초록, 파랑 분포와 가장 작은 값, 가장 큰 값, 평균을 보인다. 0과 1 밖의 값은 끝 칸에 센다.
- 3D Preview 탭은 출력들을 구, 상자, 원기둥, 판에 입혀 보인다. 자리는 출력의 이름과 쓰임으로 고른다: BaseColor, Albedo, Diffuse는 색, Normal Map 쓰임은 노멀, Roughness, Metallic, AO, Emissive는 그 값, 이름이 ORM이나 RMA로 끝나면 채널 셋이다. 알 수 없는 첫 출력은 색이다. 내보내거나 머티리얼을 만들지 않고 바로 본다. 끌어서 돌리고 휠로 다가간다. 탭이 앞에 있을 때만 계산한다. 방향광 둘과 하늘 빛을 CPU로 계산하는 간단한 모습이라 레벨에서 보이는 것과 같지는 않다.
- 계산하지 못하면 경고 그림을 보이고 까닭을 툴팁과 제목 줄에 적는다.

### 7.4 내보내기

Export Textures를 누르면 출력마다 이름, 크기, 쓰임을 적은 창이 열린다. 끈 출력은 건드리지 않고, 편집기를 닫을 때까지 끈 채로 남는다.

창에서 켠 출력마다 `<그래프 폴더>/<그래프 이름>_<출력 이름>` `Texture2D`를 만든다.

1. 모든 그림을 먼저 계산한다. 그래프에 문제가 있으면 아무 에셋도 건드리지 않는다.
2. 이미 있는 텍스처는 원본, 압축 설정, sRGB만 바꾼다. 에셋 id가 그대로라 머티리얼의 참조가 이어진다. 바꾼 것 전부가 실행 취소 한 번이고, 저장은 사용자가 한다.
3. 없는 텍스처는 새로 만들어 저장한다. 만들기는 되돌리기에 들지 않는다(다른 에셋 만들기와 같다).
4. 같은 이름의 에셋이 `Texture2D`가 아니거나 파일에서 임포트한 텍스처면 내보내기를 거부한다. 임포트한 텍스처를 바꾸면 다음 재임포트가 결과를 지우기 때문이다.

결과와 실패는 셸 알림으로 보인다.

## 8. 남은 일

- 메시의 노멀과 가림을 굽는 입력.
- 에셋 브라우저에서 텍스처나 머티리얼을 끌어다 놓아 노드 만들기.
- 텍스처, 그래프, 머티리얼 참조를 의존 색인에 올리기.

## 9. 시험

| 자리 | 보는 것 |
|---|---|
| `TextureGraph/Tests` | 타입 등록과 새 에셋의 빈 문서, 저장된 에셋이 찾는 타입 id |
| `TextureGraphTools/Tests` | 등록과 연결 규칙, 핀 값, 노드마다의 결과, 이음매, 순서와 재경유, 문제 보고, 출력 형식, worker를 써도 같은 결과, 지문, 부르는 그래프 펴기, 머티리얼을 묻는 내용과 문제 |
| `Developer/MaterialCompiler/Tests`, `Developer/MaterialCook/Tests` | 결과 노드의 핀 하나만 번역하기, 속성을 정하는 자리 |
| `Editor/EditorMaterial/Tests` | 머티리얼 굽기: 속성, 함수 출력, 다시 굽기, 까닭 |
| `TextureGraphGpu/Tests` | 셰이더를 모든 형식으로 컴파일하기 |
| `EditorTextureGraph/Tests` | 만들기, 등록 되감기, 창의 탭과 명령, 바뀐 미리보기만 계산, 고정, 텍스처 노드, 내보내기의 만들기와 갱신과 거부와 되돌리기, 출력 고르기, 텍스처 읽기, 채널, 분포, 자동 갱신, 확대, 3D 미리보기 |

셸 self-test(`RocksStrata`)는 새 그래프를 만들어 창을 열고 명령과 미리보기를 돌리고, 모든 노드를 GPU와 CPU로 계산해 견준 뒤 `TextureGraphWindow.ppm`을 남긴다.

## 10. 엔진 플러그인으로 옮기기

텍스처 그래프를 엔진 플러그인 `Engine/Plugins/Editor/TextureGraph`로 옮긴다. 기본으로 켜져 있고 프로젝트가 끌 수 있다(2026-12-31, 사용자 승인. UE도 `Engine/Plugins/TextureGraph` 플러그인이다). 기능과 화면은 바뀌지 않는다. GPU 계산과 3D 미리보기(PR 8)가 트렁크에 병합된 뒤에 옮긴다. 이 장의 경로와 이름은 PR 8의 머리 `aade1b711f` 기준이다.

### 10.1 결정

- **TGD8 이름과 식별자를 바꾸지 않는다.** 모듈, 타입, 이름공간, `rocksids`, 노드 종류 이름, 핀 key, 아이콘 key가 그대로다. 그래서 전에 저장한 그래프가 그대로 열린다. 문구 key만 바뀐다(10.3절). 저장한 그래프는 문구 key를 담지 않는다.
- **TGD9 셰이더가 있는 모듈은 `Editor` 종류다.** `TextureGraphGpu`가 `Developer`면 플러그인을 켠 Commandlet에도 들어가고, 쿠커에만 있는 셰이더 타입 때문에 게임이 쿠킹본을 열지 못한다([ShaderSystem](ShaderSystem/README.ko.md) 16.7절 SSD111).
- **TGD10 프로젝트가 끈 플러그인은 모듈 표에서 빠진다.** 그러면 그 모듈은 시작하지 않고 타입, 셰이더, 메뉴도 없다. 모듈을 올리는 곳, 에셋 타입, 셰이더, 아이콘이 저마다 "프로젝트가 껐는가"를 묻지 않아도 된다. 빼는 일은 플러그인 공통 기반인 FL0a가 한다(10.4절). Modular 빌드는 표를 만들 때 DLL을 이미 적재하므로, 끈 플러그인의 DLL이 없거나 깨지면 에디터가 뜨지 않는 것은 그대로다.
- **TGD11 에셋이 어느 플러그인 것인지는 공통 조회에 묻는다.** 꺼진 플러그인은 타입도 등록하지 않으므로, 타입 등록부에 물어서는 까닭을 알 수 없다. 조회와 문구는 FL0e가 만들고 에셋, 액터, 컴포넌트가 함께 쓴다(10.6절).
- **TGD12 엔진 모듈은 이 플러그인을 모른다.** `Core`와 `Engine/Source`의 빌드 규칙과 코드에 `TextureGraph` 이름을 남기지 않는다. 예외는 self-test의 창 목록 한 줄(10.6절), 플러그인 조회의 사용 예와 시험이 견본으로 적은 이름(`BuiltPlugins.h`, `PluginTypeOwnersTests`, `ShellMissingPluginsTests`), 다른 기능이 우연히 같은 이름을 쓰는 시험(`MaterialTextureSampleGraphTests`, `BakeMaterialTextureExtractTests`)이다. 주석이 이 문서의 절을 가리키는 것은 된다.

### 10.2 플러그인

```text
Engine/Plugins/Editor/TextureGraph/
  TextureGraph.rocksplugin
  Content/Editor/Icons/        AssetBrowser/TextureGraph.svg, TextureGraphEditor/*.svg
  Content/Localization/en/     EditorTextureGraph.json5, TextureGraphTools.json5, Meta/TextureGraph.json5
  Shaders/                     TextureGraphNode.rsf, TextureGraph*.rsh
  Source/TextureGraph/         Runtime
  Source/TextureGraphTools/    Developer
  Source/TextureGraphGpu/      Editor
  Source/EditorTextureGraph/   Editor
```

```json
{
  "fileVersion": 1,
  "version": 1,
  "versionName": "1.0",
  "friendlyName": "Texture Graph",
  "description": "Makes textures from node graphs in the editor.",
  "category": "Editor",
  "enabledByDefault": true,
  "modules": [
    { "name": "TextureGraph", "type": "Runtime", "requiresEditorData": true },
    { "name": "TextureGraphTools", "type": "Developer", "requiresEditorData": true },
    { "name": "TextureGraphGpu", "type": "Editor" },
    { "name": "EditorTextureGraph", "type": "Editor", "loadingPhase": "PostEngineInit" }
  ]
}
```

- 모듈 규칙은 `PluginModuleRules`를 상속한다. `Group`과 `LoadingPhase` 재정의는 지운다(기술자가 정한다). 의존과 Unity 설정은 그대로다.
- `TextureGraphGpu`는 기본 단계다. 셰이더 타입이 있는 모듈은 실행 파일의 종류와 상관없이 `PostEngineInit`이면 안 된다([ShaderSystem](ShaderSystem/README.ko.md) 16.7절).
- `EditorTextureGraph`는 `PostEngineInit`이다. 셸이 선 뒤에 시작해야 편집기와 메뉴를 등록할 수 있다.
- 다른 플러그인에 기대지 않으므로 `plugins`가 없다. 머티리얼 굽기(`EditorMaterial`의 `MaterialBakery`)는 엔진 모듈에 기댄다.
- `TextureGraph`와 `TextureGraphTools`에는 `requiresEditorData`를 적는다. 기본으로 켜진 플러그인은 Program이 아닌 타깃에 모두 들어가므로, 적지 않으면 `Sandbox`와 `SandboxServer`, 프로젝트의 Game 타깃이 Runtime 모듈을 싣는다. 편집 문서만 있는 에셋이라 편집 데이터가 없는 실행 파일에서는 쓸 곳이 없다. 게임이 쓰는 것은 내보낸 `Texture2D`뿐이다(TGD1).
- 에디터와 에셋 도구(`ProjectPluginModules`)는 프로젝트를 Editor 문맥으로 풀므로 이 표시가 있어도 두 모듈을 찾는다.

PR 8이 `GraphView`, `MaterialCompiler`, `MaterialCook`, `EditorMaterial`, `UiCore`에 더한 자리는 다른 기능도 쓸 수 있는 것이라 엔진에 남긴다. 그 코드의 주석이 이 문서의 5.8절을 가리키는 것은 그대로 둔다.

### 10.3 연결을 옮기는 곳

| 지금 | 옮긴 뒤 |
|---|---|
| `AssetTypeSession.h`의 `AssetTypeModules`에 있는 `TextureGraph`와 그 설명 | 지운다. 켜진 플러그인의 Runtime 모듈로 등록된다(10.4절) |
| `ProductAssetHooks.Build.cs`의 의존과 설명 | 지운다 |
| `StrataModules.cpp`의 `StrataFeatureModules`에 있는 `EditorTextureGraph` | 지운다. FL0a가 켜진 플러그인의 `PostEngineInit` 모듈을 모아 기능 모듈 뒤에 올리므로 이름을 적지 않는다. `EditorMaterial`은 기능 모듈이라 먼저 있다 |
| `RocksStrata.Build.cs`의 `DynamicModules` | 지운다. 켜진 플러그인의 모듈은 빌드가 표에 넣는다 |
| `FoundationTests.Build.cs`의 `EngineTestModules`, `EngineTestDependencies` | `PluginTestModules`의 `Editor/TextureGraph/TextureGraph`, `Editor/TextureGraph/TextureGraphTools` |
| 같은 파일의 `EditorTestModules`와 의존 목록 | `EditorPluginTestModules`의 `Editor/TextureGraph/EditorTextureGraph`. 시험만의 의존(`AssetTestFixtures`, `ContentHashing`)은 남는다 |
| `Foundation.Target.cs`의 EngineTests, EngineModular, EditorTests | `Plugins`에 `TextureGraph`를 더한다. Program 타깃은 적은 플러그인만 켠다 |
| `Commandlet.Target.cs`, `SandboxSource.Target.cs` | `Plugins`에 `TextureGraph`를 더한다. 셰이더 타입은 들어가지 않는다(TGD9). `SandboxSource`는 원본 에셋을 여는 Program이라, 빠지면 `SandboxTestContent`를 열 때마다 모듈이 없다는 Warning이 난다 |
| `Programs/Rocks.Tooling.Checks/LocalizationAllowList.json5`의 `TextureGraphCallPin`, `TexturePinValue` | 지운다. 이 검사(LP2)는 `Engine/Source/Runtime`과 `Templates`만 보므로, 남겨 두면 맞는 선언이 없어 실패한다 |
| `AssetKindRegistryTests.cpp`의 `toolName != "TextureGraph"` | 지운다. 같은 확인을 플러그인의 시험이 한다 |
| 옮기는 모듈 넷의 `Build.cs` 설명 | `AssetTypeModules`, `StrataFeatureModules`, `Engine/Shaders/Private/TextureGraph`, `Developer module`을 말하는 문장을 고친다 |
| 시험의 `"../../EditorBackend/Tests/…"`, `"../../GraphView/Tests/…"` | `"EditorBackend/Tests/…"`, `"GraphView/Tests/…"`(에디터 시험의 include 루트 기준) |
| `Engine/Shaders/Private/TextureGraph` | `Shaders/`. 셰이더 안의 include와 셰이더 타입의 원문 경로를 `/Plugin/TextureGraph/…`로 바꾸고 소속을 `ShaderTypeOwner::EnginePlugin`으로 한다. `/Engine/Private/Common/ShaderPrelude.rsh`는 그대로다 |
| `Engine/Content/Localization/en`의 세 테이블 | `Content/Localization/en`. 플러그인의 문구 key는 플러그인 이름으로 시작해야 하므로([Localization](Localization/README.ko.md) 4.3절), `TextureGraphEditor.*` 58개는 `TextureGraph.Editor.*`로, `AssetKind.TextureGraph`는 `TextureGraph.AssetKind`로 코드와 함께 바꾼다. `TextureGraphTools`의 key는 이미 `TextureGraph.`로 시작한다. 그 뒤 `text-sync`와 `text-check`를 돌린다 |
| `Engine/Content/Editor/Icons`의 다섯 그림 | `Content/Editor/Icons`의 같은 하위 폴더. key가 그대로라 코드는 바뀌지 않는다(10.5절) |
| `EditorFont`가 빌려 쓰는 `TextureGraphEditor/ExportTextures` 그림 | 엔진의 `FontEditor/ExportFont`로 같은 그림을 따로 둔다. 플러그인을 꺼도 글꼴 편집기의 내보내기 그림이 남는다 |

`TextureGraphTools.json5`는 Localization이 PR 8 위로 다시 맞춘 커밋에서 생긴다. 그 커밋을 이동보다 먼저 합친다. `Sandbox`에는 이 플러그인의 모듈이 없다(10.2절). `TextureGraphGpu.Build.cs`의 "the Sandbox self test link it"은 사실이 아니므로 고친다. GPU와 CPU의 비교는 `RocksStrata`의 self-test가 한다.

이동은 `git mv`로만 한 커밋과 내용을 고친 커밋을 나눈다. 이력이 이어지고, 고친 줄만 검토할 수 있다.

### 10.4 기대는 기반

플러그인 공통 기반은 이 일이 만들지 않는다. 다른 설계가 만든 것을 쓴다.

| 기반 | 만드는 곳 | 텍스처 그래프가 쓰는 것 |
|---|---|---|
| FL0a | 식생 설계 1.5절 | 프로젝트가 켜지 않은 엔진 플러그인의 모듈을 `Launch`가 첫 모듈을 시작하기 전에 표에서 뺀다. 켜진 플러그인의 `PostEngineInit` 모듈을 셸 뒤에 올린다 |
| FL0b | 식생 설계 1.5절 | 에셋 명령과 에디터 소스 프로젝트가 켜진 플러그인의 Runtime, Developer 모듈을 시작한다. 그래서 `TextureGraph` 타입이 그 도구들에도 등록된다. 에디터 셸은 에셋을 열기 전에 엔진 모듈 묶음이 `Default` 단계의 플러그인 모듈까지 시작하므로 따로 받을 것이 없다 |
| FL0e | 식생 설계 1.4절 | 타입 id로 플러그인의 표시 이름, 형식 이름("Texture Graph"), 까닭(꺼짐, 빌드에 없음)을 묻는 조회와 그 문구 |
| PS1 | ShaderSystem 16.7절 | `Shaders` 폴더를 `/Plugin/TextureGraph`로 연결한다. 켜진 플러그인을 고르는 `Projects`의 `FindBuiltPlugins` |
| PS2 | ShaderSystem 16.7절 | 셰이더 모듈의 종류와 단계를 보는 정책 |

FL0b의 hook 묶음과 쿠킹 처리기 묶음은 쓰지 않는다. 텍스처 그래프는 에셋 hook도 쿠킹 처리기도 등록하지 않는다. 문서와 배치가 모두 EditorOnly라 쿠킹한 에셋은 비어 있다.

**설치 SDK의 게임 빌드.** SDK의 세 변형이 모든 엔진 플러그인을 싣고 게임 빌드가 그 기술자를 읽으므로(FL0d = [빌드 타깃](BuildTargets/03-Design/03.14-SdkEnginePlugins.ko.md) 3.14절 BS14c), SDK 프로젝트도 텍스처 그래프를 끌 수 있다.

**번역.** 플러그인의 문구 테이블은 실행 중에 읽지 않는다. `HostTextService`는 엔진과 프로젝트의 루트만 읽는다. 영어는 원문이 코드에 있어 그대로 나온다. 지금은 영어 테이블만 있으므로 화면은 바뀌지 않지만, 번역을 넣기 전에 플러그인의 루트도 읽게 해야 한다(Localization의 후속). `EditorAgent`도 같다.

`--run=text-sync`는 디스크의 모든 엔진 플러그인에서 문구를 모으므로, 프로젝트가 끈 플러그인도 빼지 않는다(FL0a).

켜고 끈 것은 에디터를 다시 시작해야 반영된다. 실행 중에는 바뀌지 않는다(UE와 같다). 코드 모듈이 있는 프로젝트는 다시 빌드도 해야 한다. 프로젝트의 manifest가 빌드할 때의 플러그인 목록과 다르면 붙이기가 거부되고, 에디터가 다시 빌드 창을 보인다.

### 10.5 셸이 플러그인을 받아들이기

**아이콘.** 셸은 켜진 플러그인(`FindBuiltPlugins`의 결과)의 `Content/Editor/Icons`를 엔진 그림 다음에 같은 그림 모음에 등록한다. key는 그 폴더에서부터의 경로다. 폴더가 없으면 넘어간다. 앞에서 등록한 key와 겹치면 그 그림만 건너뛰고 Warning에 플러그인 이름과 key를 적는다. 지금의 폴더 등록은 처음 겹친 그림에서 멈춰 그 뒤의 그림을 모두 잃으므로, 이어 가는 등록을 더한다. 등록하는 때가 프로젝트의 플러그인 목록을 읽기 전이므로, 목록은 `<엔진>/Plugins`의 카탈로그와 모듈 표로 고른다(`ProjectPluginSet`은 쓰지 않는다).

**플러그인 모듈을 올리지 못한 경우.** `EditorTextureGraph`가 시작하지 못하면 Error 로그를 남기고 에디터는 뜬다. 그때 그래프를 열면 10.6절의 셋째 문구가 나온다. 나머지 셋은 엔진 모듈 묶음과 함께 시작하므로, 하나라도 실패하면 엔진 모듈이 실패한 것과 같이 에디터가 뜨지 않는다.

### 10.6 플러그인이 꺼진 프로젝트의 그래프 에셋

에셋은 지워지거나 바뀌지 않는다. 다시 켜고 에디터를 시작하면 전과 같이 열린다. 꺼진 동안의 동작은 다음과 같다.

| 하는 일 | 동작 |
|---|---|
| 에셋 브라우저에서 보기 | 보인다. 형식 이름은 FL0e의 조회에서 얻는다. 그래서 형식 거르개에도 `Unknown`이 아니라 `Texture Graph`로 나오고, 모르는 형식의 Warning은 남기지 않는다. 그림은 모르는 형식의 것이고, 툴팁에 어느 플러그인이 꺼졌는지 적는다 |
| 두 번 누르기, Reference Viewer의 Open | 창을 열지 않고 아래 문구를 셸 알림으로 보인다. Open 항목은 지금처럼 회색으로 두고 툴팁에 같은 까닭을 적는다 |
| 옮기기, 이름 바꾸기, 복제, 지우기 | 지금 모르는 형식에 하는 것과 같다. 이 일이 동작을 바꾸지 않는다 |
| 새로 만들기 | 메뉴에 Texture Graph가 없다 |
| 내보낸 텍스처 | 보통의 `Texture2D`라 그대로 쓰인다 |
| 에셋 명령과 쿠킹 | 성공과 실패를 정하는 규칙은 지금과 같다. 모르는 형식 때문에 실패할 때 플러그인 이름과 까닭을 함께 적는다 |

문구는 세 가지다. 앞의 둘은 FL0e의 것이고 셋째는 이 일이 더한다. `{Plugin}`은 기술자의 `friendlyName`이다.

| 까닭 | 문구 |
|---|---|
| 프로젝트가 껐다 | `{Asset} needs the {Plugin} plugin, which this project turns off. Turn it on in {ProjectFile} and restart the editor.` |
| 이 에디터에 들어 있지 않다 | `{Asset} needs the {Plugin} plugin, which is not part of this editor build.` |
| 플러그인은 있지만 편집기가 올라오지 못했다 | `{Asset} cannot be opened because the {Plugin} plugin failed to load. See the Output Log.` |

어느 플러그인의 것도 아닌 모르는 형식을 두 번 누르면 지금 에셋 브라우저는 로그만 남기고 Reference Viewer는 아무것도 하지 않는다. 두 곳 모두 `No editor is available for {Asset}.`을 알림으로 보인다.

타입 id는 `7601c49bb0e240958621352bb538e0e1`이다. 이동해도 바뀌지 않으므로 FL0e의 조회가 이동 전에 저장한 에셋도 찾는다.

끈 플러그인도 타입만은 등록하는 안은 버렸다. 끈 플러그인의 코드가 돌아, 끄는 까닭이 그 플러그인의 문제일 때 막지 못한다.

**self-test.** `ShellSelfTest.cpp`의 창 목록에 "필요한 플러그인 모듈" 칸을 더하고 `TextureGraph` 줄에 `EditorTextureGraph`를 적는다. 판정은 모듈 표로 한다.

- 표에 없으면 건너뛰고, 건너뛴 창과 까닭을 Info로 남긴다.
- 표에 있으면 반드시 돈다. 모듈이 시작하지 못했거나 형식이 등록되지 않았으면 실패다. "형식이 없으니 건너뛴다"고 판정하지 않는다. 그러면 플러그인이 망가진 것을 통과로 센다.

### 10.7 시험

공통 기반의 시험은 만드는 설계에 있다. 여기서는 텍스처 그래프와 셸의 것만 본다.

| 자리 | 보는 것 |
|---|---|
| EditorFramework 아이콘 | 플러그인 그림이 등록됨. 폴더 없음. 겹치는 key가 있어도 그 뒤의 그림은 등록됨. 할당 실패 |
| AssetBrowser | 끈 텍스처 그래프의 에셋이 보임. 두 번 누르면 까닭마다 맞는 알림. Open이 회색. 어느 플러그인 것도 아닌 형식 |
| self-test 목록 | 표에 없으면 건너뜀, 표에 있는데 형식이 없으면 실패 |
| TextureGraph | 타입 id가 그대로임. 이동 전에 저장한 그래프 패키지를 열어 노드, 핀 값, 연결, 배치가 같음 |
| TextureGraphGpu | 셰이더를 모든 형식으로 컴파일. 엔진의 `EngineShaderCompileMatrixTests`는 플러그인을 보지 않는다. 시험은 EditorTests에 두고, 워커를 쓰므로 그 타깃의 `PrerequisiteTargets`에 `ShaderCompileWorker`를 더한다. 동반 타깃은 매크로가 같아야 하는데, EditorTests는 에디터 코드를 켜고 워커는 켜지 않는다 |
| Rocks.Build.Tests | `Sandbox`와 `SandboxServer`에 이 플러그인의 모듈이 없음 |

화면으로 두 가지를 확인한다.

1. 기본 프로젝트의 self-test: `TextureGraphWindow.ppm`이 이동 전과 같고, GPU와 CPU의 비교를 통과한다.
2. 텍스처 그래프를 끈 시험 프로젝트(코드 모듈 없음): 그 에셋의 타일과 툴팁, 두 번 눌렀을 때의 알림, 만들기 메뉴. 로그에 `TextureGraph` 모듈의 시작과 셰이더 컴파일이 없다.

### 10.8 순서

통합 묶음 push → PR 8 병합 → Localization의 커밋 → FL0a, FL0b, PS1, PS2 → 이동(TP1) → TP2. 이동은 FL0d를 기다리지 않는다(10.4절).

| 단계 | 내용 | 기다리는 것 |
|---|---|---|
| TP1 | `git mv`와 10.3절, 10.5절의 아이콘 폴더, self-test 목록 | PR 8, Localization의 커밋, FL0a, FL0b, PS1, PS2 |
| TP2 | 10.6절의 화면과 문구, 끈 프로젝트의 화면 확인 | TP1, FL0e |

**TP1은 코드와 시험까지 끝났다(2027-01-03).** 이 문서 3장, 6.4절, 7장, 9장의 경로를 고쳤다. Rocks Strata 22장과 30.7절, 저장소 배치에는 옛 경로도 SDK의 한계를 적을 까닭도 남지 않아 고칠 것이 없었다. 남은 확인은 빌드한 뒤에 한다: 10.7절의 첫째 화면, 그리고 이동 전 에디터가 저장한 그래프 패키지를 열어 견주기.
