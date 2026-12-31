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

`Runtime/TextureGraph`의 `TextureGraph`가 문서(`GraphDocument`)와 배치(`GraphDocumentLayout`)를 쥔다. 둘 다 EditorOnly라 쿠킹한 패키지에는 내용이 없다. 모듈은 에셋 타입 모듈 목록(`AssetTypeModules`)에 있다.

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

`TextureGraphEvaluator::Record`가 노드 하나의 그림을 만드는 계산의 목록(`TextureGraphProgram`)을 적는다. 목록은 문서를 가리키지 않아 렌더 스레드로 넘길 수 있다. `Developer/TextureGraphGpu`가 그것을 실행한다.

- 셰이더는 `Engine/Shaders/Private/TextureGraph`에 있다. `TextureGraphNode.rsf` 하나가 커널 번호(`TextureShaderKernel`)마다 다른 셰이더가 되고, 노드의 셈은 분류마다 나눈 `.rsh`에 있다.
- 계산은 RGBA32F로 하고, 앞 계산의 그림을 읽어 차례로 그린다. Auto Levels처럼 그림 전체를 보는 노드와 Distance처럼 여러 번 도는 노드는 계산 여럿이 된다.
- 편집기는 `TextureGraphGpuQueue`에 맡기고 다음 프레임에 결과를 받는다. 그동안 화면은 멈추지 않고 앞 그림을 보인다. 내보내기는 끝날 때까지 기다린다.
- 색 하나로 정해지는 결과는 맡기지 않고 바로 계산한다.
- 셰이더를 지원하지 않는 장치면 그 뒤로 묻지 않고 CPU로 계산한다.

두 계산의 차이는 화소마다 정한 범위 안이어야 한다. 노드에 값을 더하거나 고칠 때는 CPU 계산, 셰이더, 비교 목록(`TextureGraphCases`)을 함께 고친다.

까닭의 문구는 종류마다 `Loc` 상수 하나다(`TextureGraphProblemText`, 키 `TextureGraph.Problem.*`). 미리보기와 알림은 이것을 `Text`로 보여 에디터 언어를 따르고, 로그는 영어 원문을 쓴다.

## 7. 편집기

`Editor/EditorTextureGraph` 모듈이다. 에셋 브라우저의 Texture 분류에서 Texture Graph를 만들고, 두 번 누르면 창이 열린다. 새 그래프에는 Output 노드 하나가 있다.

### 7.1 창

왼쪽 위 Preview와 3D Preview, 왼쪽 아래 Palette와 Histogram, 가운데 Graph 탭이다. 툴바는 다음과 같다.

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
| `Runtime/TextureGraph/Tests` | 타입 등록과 새 에셋의 빈 문서 |
| `Developer/TextureGraphTools/Tests` | 등록과 연결 규칙, 핀 값, 노드마다의 결과, 이음매, 순서와 재경유, 문제 보고, 출력 형식, worker를 써도 같은 결과, 지문, 부르는 그래프 펴기, 머티리얼을 묻는 내용과 문제 |
| `Developer/MaterialCompiler/Tests`, `Developer/MaterialCook/Tests` | 결과 노드의 핀 하나만 번역하기, 속성을 정하는 자리 |
| `Editor/EditorMaterial/Tests` | 머티리얼 굽기: 속성, 함수 출력, 다시 굽기, 까닭 |
| `Editor/EditorTextureGraph/Tests` | 만들기, 등록 되감기, 창의 탭과 명령, 바뀐 미리보기만 계산, 고정, 텍스처 노드, 내보내기의 만들기와 갱신과 거부와 되돌리기, 출력 고르기, 텍스처 읽기, 채널, 분포, 자동 갱신, 확대, 3D 미리보기 |

셸 self-test(`RocksStrata`)는 새 그래프를 만들어 창을 열고 명령과 미리보기를 돌리고, 모든 노드를 GPU와 CPU로 계산해 견준 뒤 `TextureGraphWindow.ppm`을 남긴다.
