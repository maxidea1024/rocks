# 가상 텍스처 — 7. 머티리얼에서 읽기

[목차](README.ko.md)

노드 `RuntimeVirtualTextureSample`과 `RuntimeVirtualTextureSampleParameter`는 이미 있고 번역만 없다(MaterialSystem 19장 `MPQ-VirtualTexture`). sparse volume texture(MaterialSystem 6.14절, Renderer 48.10절)와 같은 길을 따른다.

## 7.1 번역

- 자원 종류 `MaterialTextureKind::RuntimeVirtualTexture`(8)를 더한다. 가상 텍스처 하나가 slot 하나다.
- 참조는 `Material::referencedVirtualTextures`(AssetId 순)이고, 파라미터 override는 `RuntimeVirtualTextureParameterOverride`다. 머티리얼 인스턴스, 함수 인스턴스, 동적 인스턴스, layer 인스턴스가 모두 받는다.
- 노드의 검사(노드 위치의 오류):
  - 에셋이 null이면 파라미터 노드는 "Missing input Virtual Texture"다. 파라미터가 아닌 노드는 UE처럼 상수를 낸다.
  - 에셋의 종류나 adaptive가 노드와 다르면 오류다. 문구에 두 값을 적는다. 에셋을 고르면 에디터가 노드의 두 속성을 맞춘다.
  - 파라미터 override와 실행 중 교체는 컴파일 때 알 수 없다. 렌더러가 묶을 때 종류를 비교해 다르면 비어 있는 것으로 묶고 Warning을 한 번 남긴다.
- 형식이 가상 텍스처를 지원하지 않으면(`MaterialTranslationTarget::runtimeVirtualTextures` 거짓) 1.2절 21의 상수다.
- 정점 단계에서도 읽을 수 있다. 화면 미분이 없으므로 미분을 주지 않은 방식은 level 방식으로 바뀐다(7.6절).
- 읽기에 쓰는 속성만 layer를 읽는다. 색만 쓰는 노드는 법선 layer를 읽지 않는다. 같은 가상 텍스처를 같은 좌표와 방식으로 읽는 노드들은 페이지 테이블을 한 번만 읽는다.

IR 연산은 넷이다. 피연산자는 연산마다 많아야 넷이라 미분과 페이지 읽기의 결과를 묶어 넘긴다. 세부는 7.6절이다.

| 연산 | 피연산자 → 결과 |
| --- | --- |
| `VirtualTextureUv` | (자원, 위치 Double3 또는 방향 Float3) → Float2. adaptive 자원의 위치는 Float4다(11.4절) |
| `VirtualTextureLoad` | (자원, UV Float2, 미분 Float4, mip 값 Float1) → Float4x4(두 level의 타일 UV, 미분, 섞는 비율, 비었음) |
| `VirtualTextureSample` | (자원, 페이지 읽기) → Float4. 즉시값은 layer |
| `VirtualTextureUnpack` | (자원, 페이지 읽기, layer 값, layer 값) → 속성. 즉시값은 속성 |

## 7.2 묶는 것

slot k의 이름은 sparse volume texture와 같은 규칙이다.

| 이름 | 내용 |
| --- | --- |
| `MaterialTexture<k>` | 페이지 테이블(`Texture2D<uint>`) |
| `MaterialTexture<k>Layer0`–`2` | 풀의 layer. 종류가 쓰는 만큼만 |
| `MaterialTexture<k>Uniforms` | 아래 상수 블록 |

상수 블록(float4 단위):

1. 타일 수 X와 Y, 가장 높은 level, mip bias(풀 + CVar)
2. 타일 크기, 테두리를 더한 타일 크기, 공간 번호, 켜짐 여부
3. 풀 텍스처 크기의 역수 xy, 비등방의 상한, 칸 하나의 level 수(adaptive가 아니면 0. 11.4절)
4. 볼륨 원점의 높은 부분 xyz, 높이의 범위(1 cm 이상)
5. 볼륨 원점의 낮은 부분 xyz, 높이의 최솟값
6. U축: 세계 → U의 xyz, 0
7. V축: 세계 → V의 xyz, 0

앞의 셋은 볼륨과 상관없는 부분(`VirtualTextureLookupConstants`)이고 VT2에서 만든다. 나머지는 VT5다.

layer는 모두 공유 샘플러 `SharedClampSampler`로 읽는다(UE도 공유 샘플러를 쓴다). 그래서 가상 텍스처는 샘플러를 하나도 쓰지 않는다. 풀에는 mip이 하나뿐이라 trilinear와 bilinear가 같다. `anisotropic_filtering`을 끄면 상한이 1이고, 셰이더가 미분에 0을 넣어 비등방을 막는다. 텍스처는 slot마다 1 + layer 수로 센다.

없는 가상 텍스처는 1×1의 0인 페이지 테이블, 검정 layer, 켜짐 0으로 묶는다.

## 7.3 계산

`Engine/Shaders/Private/VirtualTexture/VirtualTextureCommon.rsh`에 두고, 다른 엔진 셰이더도 같은 함수를 쓴다. adaptive인 자원은 `VirtualTextureAdaptive.rsh`로 자리를 찾는다(11.4절). 아래의 1과 4–6이 달라지고 나머지는 같다.

1. UV = ((위치 − 원점)·U축, (위치 − 원점)·V축). 빼기는 Double이고 결과는 float다. 주소 방식은 `Clamp`(페이지 안쪽 반 texel에서 자름)와 `Wrap`이다.
2. 변화량은 level 0의 texel 단위다: UV 미분 × 타일 수 × 타일 크기. level = 0.5 × log2(변화량²) + 풀의 bias + 노드의 bias. 비스듬한 면은 짧은 쪽 변화량을 쓰되 비율을 `max_anisotropy`로 자른다. 샘플러가 비등방이 아니어도 그렇다(UE와 같다). view의 자동 mip bias는 번역이 미분이나 mip 값에 넣는다(7.6절). 여기서는 다시 더하지 않는다.
   - level 방식은 미분을 쓰지 않는다. level = 내림(mip 값 + 풀의 bias)이고, noise도 두 level 섞기도 없다. 피드백도 그 level 하나다(UE와 같다).
3. 미분 방식에서 noise를 쓰는 view는 (픽셀, 프레임 mod 8)의 noise를 더해 내린다. 아니면 두 level을 읽어 섞는다. 둘째가 비었으면 첫째만 쓴다. 가장 높은 level에서 자른다.
4. 페이지 = UV × 타일 수를 level만큼 내린 것. 페이지 테이블의 그 mip을 읽는다.
5. 값이 0이면 비었음이고 결과는 1.2절 21의 상수다.
6. 아니면 항목의 level로 페이지 안의 자리를 다시 구하고 풀의 UV를 만든다. 미분은 그 level의 texel 단위로 바꾼다.
7. layer를 읽고 2.4절의 배치대로 푼다. 높이 = 값 × 범위 + 최솟값이고 세계 Z다.
8. 피드백: 요청한 level(noise를 더한 뒤)의 페이지를 4.4절의 규칙으로 적는다. 두 level을 섞는 view는 둘을 번갈아 적는다. 한쪽만 적으면 다른 쪽이 끝내 오지 않아 화면이 계속 흐리다. 고르는 식은 (프레임 + 화면 타일 x + 화면 타일 y + 바퀴 번호)의 홀짝이다. 이웃한 화면 타일이 서로 다른 level을 적으므로 두 level이 모두 프레임마다 쓴 것으로 남는다. 바퀴 번호가 있어 두 바퀴 뒤에는 모든 픽셀이 두 level을 다 적는다. `enableFeedback`을 끈 `MipLevel` 방식은 적지 않는다. 비었거나 꺼진 가상 텍스처도 적지 않는다.

## 7.4 노드와 재귀

가상 텍스처에 **그리는** 머티리얼이 같은 가상 텍스처를 **읽으면** 순환이다. 지형 머티리얼이 그렇다. `RuntimeVirtualTexturePassSwitch` 노드나 출력 노드가 두 길을 나눈다. 페이지 그리기 pass에서는 모든 가상 텍스처를 비어 있는 것으로 묶는다(VTD16). 머티리얼 에디터는 출력 노드로 이어지는 읽기 노드에 Warning을 단다.

## 7.5 스키마와 에셋(VT5a)

sparse volume texture의 길(MaterialSystem 6.14절 1–3항)을 그대로 따른다. 여기에는 다른 점과 이름만 적는다.

1. **역할.** `MaterialAssetReferenceRole::VirtualTexture` = 13. 두 노드의 `virtualTexture` 속성을 이 역할로 선언한다.
2. **노드 속성.** 두 노드에서 `singlePhysicalSpace`를 지운다(VTD5). `RuntimeVirtualTextureMaterialType`은 RenderData의 `VirtualTextureContent`와 값이 같은 사본이므로 지우고 그것을 쓴다. `.Missing(MaterialPrerequisite::VirtualTexture)`를 지우고 `LoweringVersion(2)`로 올린다. 스트리밍 가상 텍스처와 material cache 노드의 선행 표시는 남는다. 그래서 `MaterialPrerequisite::VirtualTexture`도 남는다.
3. **머티리얼의 테이블.** `Material::referencedVirtualTextures`와 `MaterialInstance::layerVirtualTextures`(둘 다 `ObjectRefArray<RuntimeVirtualTexture>`, Hard). 번호 공간은 `MaterialReferenceTables::virtualTextures`다. Material 모듈이 `VirtualTextureTypes`에 의존한다(VTD2).
4. **override.** `RuntimeVirtualTextureParameterOverride { key; ObjectRef<RuntimeVirtualTexture> value; }`. `MaterialInstance`, `MaterialFunctionInstance`의 `virtualTextureOverrides`가 이 형식이 된다. 저장된 옛 값은 없다(두 노드가 쿠킹된 적이 없다). 함수 인스턴스의 override는 텍스처처럼 머티리얼 테이블에 합친다. 선행 검사의 `virtualTextureOverrides` 두 줄을 지운다.
5. **해석.** `ResolveMaterialInstanceParameters`가 SVT와 같은 규칙으로 유효 값을 고른다. override의 내용 종류와 adaptive가 파라미터의 기본 에셋과 다르거나 override의 에셋을 읽을 수 없으면 그 override만 버리고 Warning을 한 번 남긴다. adaptive의 비교는 에셋에 그 필드가 생기는 VT8에서 넣는다. 번역된 식이 기본 에셋의 배치를 읽기 때문이다. UE는 검사하지 않아 뒤섞인 채널을 읽는다.
6. **쿠킹.** 참조 동기화, 번호 대조(`MaterialReferencesOutOfSync`), 번호 연결(`MaterialTranslationLinker`), 파라미터 테이블, 따라가는 의존의 타입 목록, 인스턴스의 override 목록에 넣는다. 에셋 자체의 쿠킹은 VT3에서 끝났다. 쓰는 텍스처 목록(`MaterialUsedTextures`)에는 넣지 않는다. 그 목록은 미리 불러 둘 텍스처를 정하는 데 쓰고, 가상 텍스처에는 불러올 그림이 없다. 목록을 만드는 번역은 `runtimeVirtualTextures`를 켠다. 끄면 가상 텍스처를 읽는 식이 상수가 되어, 그 식의 좌표로만 쓰인 보통 텍스처가 목록에서 빠진다.
7. **에디터.** override의 형식이 바뀌므로 이 단계에서 함께 맞춘다. 인스턴스 편집기의 칸(`MaterialInstanceCell::VirtualTexture`)과 복사와 붙여넣기, 노드의 에셋 칸, 두 번 눌러 Asset Browser에서 보이기, 에셋을 그래프에 놓으면 생기는 노드(`Material.RuntimeVirtualTextureSample`)다. 에셋을 놓거나 고르면 노드의 `materialType`과 `adaptive`를 에셋에 맞춘다(UE와 같다).
8. **교환.** Unreal 교환이 쓰는 인스턴스 override의 값이 에셋 참조의 모양으로 바뀐다(`ExchangeParameterOverrides`).

## 7.6 번역(VT5b)

**사실.** 번역은 에셋마다 `MaterialVirtualTextureFacts { VirtualTextureContent content; bool adaptive; }`를 받는다. 둘 다 번역 키에 든다. adaptive면 다른 함수로 읽는다(11.4절). 타일의 크기와 수는 상수 블록으로 오므로 키에 들지 않는다.

**종류.** `IrTextureKind::RuntimeVirtualTexture` = 8. 샘플러 출처는 None이다. `TextureSample` 계열, Custom 입력, `TextureProperty`는 sparse volume texture처럼 거부한다. 이 값을 내는 노드 핀은 없다. 두 노드가 속성으로만 받는다.

**번역 대상.** `MaterialTranslationTarget::runtimeVirtualTextures`를 더한다. 셰이더 형식에 `pixelStorage` 기능이 있으면 참이고 `MakeMaterialTranslationTarget`이 정한다. 번역이 읽으면 `MaterialTargetField::RuntimeVirtualTextures`로 기록하고 번역 키에 든다. 스트리밍 가상 텍스처의 `virtualTexturing`은 따로 남고 거짓이다. 하나로 쓰면 가상 샘플러 종류를 고른 보통 텍스처 노드가 모두 선행 오류가 된다. `VirtualTextureFeatureSwitch`는 새 값을 읽는다. 지금 이 스위치가 고르는 것은 런타임 가상 텍스처뿐이다.

**노드 lowering.** 순서와 오류는 UE(`MaterialExpressions.cpp:3324–3720`, `HLSLMaterialTranslator.cpp:8686–8837`)와 같다.

1. 파라미터 노드의 에셋이 null이면 "Missing input Virtual Texture" 오류다. 파라미터가 아닌 노드의 에셋이 null이면 모든 출력이 상수다. 형식이 가상 텍스처를 지원하지 않거나(`runtimeVirtualTextures` 거짓) UI와 PostProcess처럼 볼륨이 있는 장면을 그리지 않는 도메인이어도 상수다. 상수가 된 노드는 진단 `VirtualTextureUnavailable`(111)을 남긴다. 도메인 때문이면 Warning이고, 셰이더 형식 때문이면 Info다. 형식은 만든 사람이 고칠 수 있는 것이 아니고 플랫폼마다 되풀이된다.
2. 에셋의 종류나 adaptive가 노드의 속성과 다르면 오류다. "Material type is '<노드>', should be '<에셋>' to match <id>", "Adaptive page table is '<노드>', should be '<에셋>' to match <id>"이다. 번역기는 에셋의 이름을 모르므로 끝에 `AssetId`를 적는다.
3. 좌표: `Coordinates`와 `WorldPosition`이 모두 이어졌으면 "Only one of 'Coordinates' and 'WorldPosition' can be used" 오류다. `Coordinates`면 그 값이 UV다. 아니면 `WorldPosition`(이어지지 않았으면 절대 세계 위치)을 `VirtualTextureUv`로 바꾼다. 카메라 기준 위치를 이으면 절대 위치로 옮긴다.
4. mip 방식:

| 방식 | 미분 | mip 값 | `VirtualTextureLoad`의 방식 |
| --- | --- | --- | --- |
| `None` | `Ddx(uv)`, `Ddy(uv)` | 0 | 미분 |
| `MipBias` | `Ddx(uv)`, `Ddy(uv)` | 입력(없으면 0) | 미분 |
| `MipLevel` | 0 | 입력(없으면 0) | level |
| `DerivativeUV` | 두 입력 | 0 | 미분 |
| `DerivativeWorld` | 두 입력을 `VirtualTextureUv`의 방향 방식으로 바꾼 값 | 0 | 미분 |

   미분 방식의 두 입력 가운데 하나라도 없으면 "Derivative MipValueMode requires connected DDX and DDY pins." 오류다.
   - 정점 단계에서는 `None`과 `MipBias`를 level 방식으로 바꾼다. mip 값은 입력이고, 없으면 0이다. 미분을 준 방식은 그대로 둔다. 보통 텍스처와 같은 규칙이다(MaterialSystem 6.10절. UE는 미분을 준 방식도 level로 바꾼다).
   - 광선과 Polyte의 compute는 해석적 미분을 쓰므로 픽셀 단계와 같다.
   - view의 자동 mip bias: Surface와 DeferredDecal 도메인의 픽셀 단계이고 모바일이 아니면 미분에 `MaterialTextureDerivativeMultiply`를 곱하고, level 방식의 mip 값에는 `MaterialTextureMipBias`를 더한다. 보통 텍스처와 같은 자리와 조건이다. 넣지 않으면 TAA와 업스케일에서 가상 텍스처만 흐리다.
5. 피드백은 늘 켜져 있고, `MipLevel` 방식이면서 `enableFeedback`을 끈 노드만 끈다(UE와 같다).
6. 출력마다 그 속성이 읽는 layer만 `VirtualTextureSample`로 읽고 `VirtualTextureUnpack`으로 푼다. 종류에 없는 속성은 연산 없이 상수다. 읽을 속성이 하나도 없으면 페이지 테이블도 읽지 않는다.

**연산의 뜻.**

- `VirtualTextureUv`: 즉시값 0은 위치(원점을 뺀다), 1은 방향(빼지 않는다)이다. 위치는 Double이다.
- `VirtualTextureLoad`: 즉시값은 주소 방식(`Clamp`, `Wrap`), 방식(미분, level), 피드백 여부다. 결과의 줄은 (UV 0, UV 1), (미분 0의 x와 y), (미분 1의 x와 y), (비었음이면 0, 섞는 비율, 0, 0)이다. 피드백은 이 연산이 요청으로 남긴다.
- `VirtualTextureSample`: 비었으면 읽지 않고 0이다. 섞는 비율이 0이면 첫째만 읽는다. 미분을 직접 주므로(`SampleGrad`) 어느 단계에서나 쓸 수 있다.
- `VirtualTextureUnpack`: 비었으면 1.2절 21의 상수다. 높이는 자원의 상수로 세계 Z가 된다. 셋째 layer를 함께 읽는 속성은 없으므로 피연산자 넷으로 충분하다. 쓰지 않는 자리에는 0을 넣는다.
- 넷 모두 텍스처 읽기의 규칙(빈도, 단계, CPU에서 접지 않음)을 따른다. 같은 피연산자와 즉시값은 한 값으로 합쳐진다. 그래서 같은 노드의 여러 출력과, 같은 방식으로 읽는 여러 노드가 페이지 테이블을 한 번만 읽는다. 피드백 여부가 다르면 합치지 않는다.
- 해석적 미분에서 이웃 자리의 값을 다시 계산할 때 `VirtualTextureLoad`는 피드백 없는 형태로 나온다. 요청은 픽셀 자신의 자리에서 한 번이다. 미분 피연산자는 이웃 자리의 값이 필요 없으므로 `TextureSample`처럼 뺀다.

**HLSL.** 가상 텍스처 slot이 하나라도 있으면 `VirtualTextureMaterial.rsh`를 include하고 `MATERIAL_USES_VIRTUAL_TEXTURE`를 1로 정의한다. 선언하는 이름은 7.2절이다. layer는 종류가 갖는 만큼 선언하고 샘플러는 선언하지 않는다. 셰이더가 읽지 않는 layer는 반영된 결과에 없으므로 묶지 않는다.

**산출물.** 산출물의 slot 종류 8, slot의 내용 종류와 adaptive(`MaterialTextureSlot::virtualTextureContent`, `isAdaptive`. 묶을 때의 비교에 쓴다), 검증(`ValidateMaterialArtifact`)의 테이블 크기 인자 `virtualTextures`를 더하고, 번역 키의 배치(13), 번역 너겟의 값 버전(7)과 id, 셰이더 특성의 버전(25)을 올린다. 머티리얼이 가상 텍스처를 읽는지는 `MaterialShaderTraits::usesVirtualTexture`가 렌더러와 셰이더 타입에 알린다. 형식이 픽셀 단계의 저장 이미지를 지원하지 않으면 1의 상수라 이 값은 거짓이다.

## 7.7 값을 렌더러로(VT5c)

- `RenderMaterialDesc::virtualTextures`와 `RenderMaterialUpdate`의 같은 목록은 `RenderVirtualTextureId`의 배열이다. 번호 공간은 7.5절 3이다. id는 에셋의 `AssetId`라(VTD18) 만들고 없애는 순서를 맞출 것이 없다. 머티리얼은 가상 텍스처가 없어도 준비된 것이다.
- 머티리얼 render cache는 파라미터 slot의 유효 값을 이 배열에 적는다. 에셋의 내용이 바뀌어도 머티리얼을 다시 만들지 않는다. 볼륨이 새 값을 보낸다. 종류나 adaptive가 바뀌면 에디터가 그 에셋을 쓰는 머티리얼을 다시 번역한다(텍스처 사실이 바뀔 때와 같은 길).
- 동적 인스턴스는 보통 텍스처의 길을 따른다. `DynamicMaterialInstance::SetVirtualTexture(slot, reference)`는 테이블의 번호를 받고, `SetVirtualTextureCount`가 테이블 뒤에 붙인 런타임 칸의 수를 알린다. 런타임 칸은 인스턴스를 가진 쪽(머티리얼 render cache의 런타임 머티리얼)이 갖는다. 에셋을 받는 API(UE `SetRuntimeVirtualTextureParameterValue`)는 `RenderMaterialScene::SetVirtualTexture`다. `AssetId`만 적고 에셋을 읽지 않으므로 내용의 종류를 그 자리에서 검사하지 않는다. 다른 종류는 묶을 때 비어 있는 것이 되고 Warning이 남는다(7.8절. UE도 이 함수에서 검사하지 않는다). null이면 비어 있는 것으로 읽는다. 런타임 칸은 파라미터마다 하나이고 처음부터 표 뒤에 있으므로, 값을 바꿔도 표의 크기와 산출물 검증의 결과가 바뀌지 않는다.
- 기본 에셋이 없는 파라미터는 번역 때 상수가 되어(1.2절 21) 읽는 칸이 없다. 인스턴스가 값을 정해도 테이블에 넣지 않는다.
- UI의 재질도 같은 수를 갖는다(`UiMaterialDesc::virtualTextureCount`). UI 영역에서는 노드가 상수이므로 산출물 검증의 크기로만 쓴다.
- Ignis의 굽기는 가상 텍스처를 비어 있는 것으로 계산한다. 굽는 결과가 카메라가 본 페이지에 따라 달라지면 안 된다. 굽기의 번역 대상은 `runtimeVirtualTextures`를 끄므로 노드가 1.2절 21의 상수가 된다. 연산 넷은 굽기의 평가기에 오지 않고, 오면 계약 위반이다. 상수가 된 머티리얼마다 `IGN021`을 Warning으로 한 번 남긴다(VT5b에서 구현했다).

## 7.8 묶기와 피드백(VT5d)

**묶기.** 머티리얼을 그리는 pass는 모두 `AppendMaterialPagedTextureBindings`를 부른다. 페이지로 나뉜 텍스처 둘(sparse volume texture와 런타임 가상 텍스처)의 slot을 여기서 함께 묶으므로 한쪽만 빠지는 pass가 없다. 가상 텍스처의 slot은 `RuntimeVirtualTextureBindings::Find`가 다음 차례로 정한다.

1. 장면에서 그 id로 보이는 가상 텍스처를 찾는다(`RuntimeVirtualTextures::Visible`). 없으면 빈 것이다.
2. 종류가 산출물의 것과 다르면 빈 것으로 묶고 머티리얼마다 Warning을 한 번 남긴다. 실행 중에 에셋을 바꾼 경우다.
3. `VirtualTextureGpu::Binding`이 준비되지 않았으면(실패한 장면 포함) 빈 것이다.
4. 페이지 테이블과 layer를 pass의 읽기로 선언하고 상수 블록을 만든다. 같은 프레임에 같은 가상 텍스처의 블록은 한 번만 만든다.

빈 것은 1×1의 0인 페이지 테이블, 검정 layer, 켜짐 0인 블록이다. 엔진이 가진 자원이고 늘 준비되어 있다.

- 한 slot이 묶는 텍스처는 많아야 넷이다. `MaterialTextureBindingsPerSlot`을 4로 올리고, sparse volume texture가 같은 상수로 크기를 정하던 배열은 자기 상수를 쓴다. 묶기 배열의 크기는 `MaterialTextureBindingCapacity`와 `MaterialPagedTextureBindingCapacity` 두 함수가 정한다.
- 셰이더의 자리는 `MaterialPassShaders::virtualTextureSlots`에 둔다. 메시 pass와 compute pass와 render target 그리기가 모두 `MaterialPassShaders::FindTextureSlots`로 찾는다.
- slot의 종류를 보는 곳은 모두 가상 텍스처를 건너뛰거나 처리한다: `RenderMaterialTable`의 크기, 상수 계산, 준비 판정, 메시 pass의 묶기, 머티리얼 기록, 안개, render target 그리기. 빠뜨리면 가상 텍스처의 번호로 보통 텍스처를 읽는다. 그리는 쪽은 `MaterialGpu::IsPagedTexture` 하나로 묻는다.
- 묶은 slot과 빈 것으로 묶은 slot의 수를 통계로 센다. 시험이 이 수를 단언한다. 그렇지 않으면 하나도 묶이지 않아도 화면만 보고는 모를 수 있다.

**언제나 빈 것으로 묶는 pass.** 페이지 그리기(VTD16), render target 그리기, 지형 풀 지도다. 뒤의 둘은 페이지보다 먼저 기록하고 결과를 여러 프레임에 걸쳐 쓴다. 그때 우연히 있던 페이지에 따라 풀의 자리가 달라지면 안 된다. 이 pass들은 `RuntimeVirtualTextureBindings::OpenScene`보다 먼저 기록하므로 따로 알릴 것이 없다. voxel cone tracing과 레이 트레이싱의 준비는 페이지 다음으로 옮겨 보통대로 묶는다. 광선이 만난 면은 피드백을 적지 않는다.

**view 상수.** `ViewConstants`의 크기는 늘리지 않는다. OpenGL ES의 compute 상수 상한까지 남은 자리가 거의 없다. noise를 쓰는지는 `viewFlags`의 bit 하나이고, 프레임 번호는 이미 있는 값을 쓴다. 다른 카메라의 view(그림자, 반사 capture)는 bit가 꺼져 두 level을 섞는다. level의 noise는 view의 값이라 깊이 pass와 base pass가 같은 픽셀에서 같은 level을 고른다. 다르면 opacity mask가 두 pass에서 달라져 구멍이 난다.

**피드백 상수.** 피드백 permutation의 셰이더만 판(저장 이미지)과 상수 블록 `VirtualTextureFeedback`을 선언한다. 블록은 두 uint4다: 칸의 크기, 이번 프레임의 자리, 바퀴 번호, view의 첫 줄, 전체 프레임 번호. 렌더러는 둘을 머티리얼의 자원과 함께 그리기마다 묶는다(`BindMaterial`). 모든 셰이더가 나눠 쓰는 상수의 자리(`RendererSharedConstantSlots`)에는 넣지 않는다. 자리가 모자라고, 가상 텍스처를 읽지 않는 그리기에는 쓸모가 없다. 판의 자리는 `writableTextures`의 둘째다. 첫째는 layer 표면의 저장 이미지다. 해시에는 전체 프레임 번호가 필요하다. 8로 나눈 나머지를 쓰면 칸의 픽셀 수가 8의 배수라 한 픽셀이 늘 같은 요청을 고른다.

**셰이더.** `VirtualTextureMaterial.rsh`가 정적 변수 하나에 이 픽셀의 상태(noise, 피드백 여부, 요청)를 둔다. `BeginMaterialVirtualTexture`가 view 상수와 픽셀 위치로 채운다. 채우지 않는 pass에서는 0이고, 두 level을 섞고 적지 않는 안전한 기본값이다. `VirtualTextureLoad`는 요청을 만나면 하나를 고른다(k번째 요청이 1/k의 확률로 남는다). pass의 픽셀 셰이더는 머티리얼을 계산한 뒤 남은 요청 하나를 판에 적는다(`WriteMaterialVirtualTextureFeedback`).

- 픽셀 위치는 view 사각형 안의 좌표다. Radia 카드만 대상 전체의 좌표를 쓴다(`MATERIAL_PASS_FEEDBACK_WHOLE_TARGET`). 카드마다 view 사각형이 달라, 빼면 카드들이 판의 같은 칸에 겹친다.
- D3D11은 픽셀 단계의 쓰기 자원과 렌더 타깃이 한 번호를 나눠 갖는다. 그래서 판을 `register(u7)`로 못박는다. 렌더 타깃은 많아야 일곱이다. FXC가 실패한 셰이더의 대체 경로(SPIRV-Cross)도 이 번호를 지킨다(ShaderSystem 7.2절 13항).

**적는 pass.** 불투명 base pass(Forward, GBuffer, layer 표면, Polyte, 지형), 물, 데칼(DBuffer와 deferred), 투명이다. 투명은 픽셀마다 조명하는 셰이더와 Deferred view에서 볼륨으로 조명하는 셰이더(`TranslucentVolumePixel`)가 모두 적는다. `MATERIAL_USES_VIRTUAL_TEXTURE`이고 pass가 `MATERIAL_PASS_VIRTUAL_TEXTURE_FEEDBACK`을 정의할 때만 판을 선언한다. 그래서 가상 텍스처를 읽지 않는 머티리얼의 셰이더는 한 byte도 달라지지 않는다. 이 셰이더에는 픽셀 단계 저장 이미지 기능이 필요하다고 `ShaderTypeDesc::materialFeatures`(VT0b)로 알린다. 피드백이 없는 permutation을 함께 두고 4.1절의 두 경우에 고른다. 구운 조명을 읽는 pass(Forward, GBuffer, layer 표면, 투명, 물)에는 정적 조명 방식마다 둘을 둔다. 번호는 방식 + 방식의 수 × 피드백(`StaticLightingFeedbackPermutation`)이다. 판이 없는 view에는 1×1의 판을 묶고 칸의 크기가 0이다.

GLES의 한 단계 텍스처는 16개까지다([Renderer 7.4절](../Renderer/07-Deferred.ko.md)). 가상 텍스처 읽기 하나는 페이지 테이블과 그 content의 물리 텍스처를 더한다. `Surface` 방식으로 볼륨 조명을 받는 투명은 렌더러의 텍스처가 구운 조명을 읽을 때 이미 16개라, 가상 텍스처를 읽으면 GLES 쿠킹이 오류로 끝난다. 그 머티리얼은 `VolumetricNonDirectional`을 쓰거나 GLES를 쿠킹하지 않는다. 시험 장면의 `M_VtReadLevelVolume`도 `VolumetricNonDirectional`이다.

Radia 카드도 적는다(UE와 같다). 카드의 임시 atlas를 view 하나로 보고 자기 자리를 판에 받는다. 적지 않으면 처음 찍힌 때의 거친 페이지가 카드에 남는다. 카드는 돌아가며 다시 찍히므로 페이지가 온 다음 바퀴에 자세해진다. 반사 capture는 찍는 순간이 한 번이라 적지 않고, 그때 있던 페이지로 읽는다.

덧그림 칸을 고르는 key는 물체의 GPU Scene 행이다. 행이 없는 데칼은 데칼의 번호, 입자는 emitter의 그리기 번호다.

**깊이.** 4.4절의 규칙을 다음처럼 구체화한다.

| 머티리얼 | 이른 깊이 시험 | 적는 칸 |
| --- | --- | --- |
| 불투명, 자르지 않음 | 켬. 깊이를 써도 자르는 픽셀이 없어 안전하다 | 불투명 |
| 자름(masked) | 켬. 깊이는 깊이 pass만 쓴다 | 불투명 |
| 픽셀 깊이를 고침 | 끔 | 덧그림 |
| Polyte(자름과 픽셀 깊이 포함) | 켬. 깊이는 이미 정해졌다 | 불투명 |
| 물: 자르지 않음 / 자름 | 켬 / 끔 | 덧그림 |
| 데칼, 투명(깊이를 쓰지 않음) | 켬 | 덧그림 |

- 자르면서 가상 텍스처를 읽는 물체가 view에 보이면 그 view는 깊이 pass를 반드시 돌리고(`VirtualTextureFeedbackNeedsDepthPass`), 그 머티리얼의 base pass는 깊이를 쓰지 않는다. layer 표면 view의 규칙과 같은 자리다. 이 까닭만으로 돌린 깊이 pass는 AO와 가림 컬링과 voxel 확산을 켤지 정하는 데 쓰지 않는다. 물체가 드나들 때 그 효과가 켜졌다 꺼지기 때문이다(`steadyPrepass`). Forward의 화면 공간 반사는 켜진 채로 HZB의 프레임만 달라지므로, 깊이 pass가 있으면 이번 프레임의 것을 쓴다.
- 이른 깊이 시험을 켤 수 없는 것은 가려진 픽셀도 적는다. 불투명 칸에 적으면 뒤에 있는 것이 앞에 보이는 것의 요청을 덮어, 보이는 면이 끝내 자세해지지 않을 수 있다. 덧그림 칸은 넷이고 프레임마다 자리가 흩어지므로 덮어도 다음에 적힌다.
- wireframe view에서는 잘린 픽셀이 깊이를 남길 수 있다. 선의 픽셀뿐이라 그대로 둔다.

**렌더러의 순서.** 렌더러는 `RuntimeVirtualTextureFeedback` 하나를 갖는다. 장면마다 다음 차례로 쓴다.

1. 페이지를 묶은 뒤 `OpenScene`에 view마다의 크기와 Radia 카드 atlas의 크기를 준다. 여기서 `PrepareFeedback`이 판의 줄을 나눈다. 반사 capture와 하늘빛 capture의 크기는 0이고, 크기가 0인 view는 줄을 받지 않는다.
2. view나 카드를 그리기 전에 `SelectView`로 줄을 고른다. 고르지 않은 동안과 줄이 없는 view에서는 1×1의 판과 0인 상수를 묶는다.
3. 그리기를 기록할 때 `Current`가 판과 상수를 준다. pass는 판을 쓰기로 선언한다. 같은 판을 여러 pass가 쓰므로 렌더 그래프가 그 사이에 순서를 둔다.
4. `CloseScene`이 판을 닫는다.

판을 만들지 못한 장면은 Error를 남기고 그 프레임에 적지 않는다. 모든 장면이 성공한 프레임이 지나기 전에는 다시 남기지 않는다. 그래서 장면 하나만 계속 실패해도 한 번이다.

**permutation 고르기.** 피드백이 있는 셰이더는 다음을 모두 지킬 때 고른다(`WritesVirtualTextureFeedback`).

- 산출물에 피드백 permutation이 있다. 가상 텍스처를 읽는 머티리얼이고 형식이 픽셀 단계의 저장 이미지를 지원한다.
- 장치에 `pixelStores`가 있다.
- 픽셀 단계의 저장 이미지 수가 장치의 상한 안이다. layer 표면의 base pass는 하나를 이미 쓴다.
- 장치가 색 대상과 저장 이미지를 합해서 세면(`DeviceLimits::pixelOutputs`), 형식이 허락하는 색 대상의 수와 저장 이미지의 수를 더해 그 안이다. OpenGL ES의 `GL_MAX_COMBINED_SHADER_OUTPUT_RESOURCES`와 Vulkan의 `maxFragmentCombinedOutputResources`다. D3D와 Metal에는 이런 상한이 없어 값이 0이고, 0은 견주지 않는다. 픽셀 단계의 storage buffer도 이 상한에 들지만 더하지 않는다. 피드백이 없는 permutation과 수가 같고, 셰이더를 열기 전에는 알 수 없다.

장치에 `pixelStores`가 있는데 상한 때문에 고르지 못하면 Warning을 한 번 남긴다. 그런 장치에서는 다른 pass가 부른 페이지와 미리 부른 페이지만 온다.

pass의 실제 색 대상 수가 아니라 형식의 최댓값으로 견준다. 깊이 pass를 반드시 돌릴지는 pass를 열기 전에 정하므로, pass마다 답이 다르면 자르는 물체가 깊이 pass 없이 이른 깊이 시험을 받는다.

**시험.** 번역은 golden과 규칙마다의 오류, 묶기는 기록 장치에서 pass의 선언과 상수, 셰이더는 세 형식의 컴파일이다. 픽셀은 VT5e다. 다음은 실수를 놓치기 쉬워 따로 둔다.

- 실제 쿠킹의 길(`MakeMaterialTranslationTarget`)로 번역한 머티리얼의 `usesVirtualTexture`가 참이다. 시험만 켜 주면 제품에서 늘 상수여도 모른다.
- 장치에 `pixelStores`가 없으면 피드백 없는 셰이더로 그린다. 기록 장치에서 고른 permutation을 본다. 실제 장치에서는 7.9절의 6단계다.
- 렌더러가 pass마다 판의 쓰기를 선언하고 묶는다. 렌더러 전체가 있어야 볼 수 있으므로 VT5e의 장면에서 페이지가 끝까지 자세해지는 것으로 확인한다. 자르는 물체와 볼륨 조명 투명과 데칼과 Radia 카드가 읽는 페이지를 따로 둔다.
- D3D11의 두 컴파일 경로에서 판의 번호가 7이다.
- 픽셀마다 가상 텍스처를 넷 읽을 때, 화면 타일 하나의 픽셀들이 한 바퀴 동안 적은 요청에 넷이 모두 있다(셰이더와 같은 식의 C++ 계산). 한 픽셀은 바퀴마다 하나를 고르므로 픽셀 하나로는 단언하지 않는다.
- 해석적 미분을 쓰는 생성 원문에서 피드백이 있는 읽기는 노드마다 하나다.
- 크기가 0인 view와 고르지 않은 view는 1×1의 판을 받고 다른 view의 줄에 적지 않는다.

## 7.9 시험 장면(VT5e)

`TestContentTerrain`이 아니라 `TestContent`에 둔다. 다른 묶음이 먼저 쓴다. Sandbox의 self-test 장면 `VT`(`MaterialSceneVirtualTexture`)가 자기 렌더러를 열고 packet을 직접 만든다. World는 쓰지 않는다. World에서 packet까지는 기록 장치의 시험이 본다.

**배치.** 위에서 수직으로 내려다보는 직교 view 하나가 장면을 그린다. Forward+와 Deferred는 렌더러를 새로 열어 따로 돌린다. 함께 그리면 한 경로가 부른 페이지를 다른 경로가 읽어, 한쪽의 피드백이 빠져도 모른다. 화면 픽셀 하나는 4 cm다. 440 cm 간격의 5 × 4칸마다 한 변 400 cm인 판을 하나씩 두고, 판은 가상 텍스처에서 읽은 값을 Unlit 색으로 낸다. 후처리 앞의 장면 색을 읽어 CPU에서 계산한 값과 모든 픽셀을 견준다. 장면의 가운데는 원점에서 수 km 떨어져 있다. 위치를 float로 빼는 실수가 드러난다.

| 칸 | 읽는 것 | 확인하는 것 |
| --- | --- | --- |
| 0–7 | 종류 여덟 | 적은 채널과 읽은 채널. 종류에 없는 속성은 상수(1.2절 21) |
| 8 | 다른 종류의 가상 텍스처 | 비어 있는 것으로 읽음 |
| 9 | 볼륨이 없는 가상 텍스처 | 비어 있는 것으로 읽음 |
| 10 | 자르는 물체 | 잘린 자리의 뒤가 보이고, 남은 자리가 자세함 |
| 11 | 겹친 투명 셋. 셋째는 adaptive다(한 축 2^11 타일) | 가상 텍스처 셋의 페이지가 모두 옴. adaptive의 결과가 보통의 것과 같음(11.8절) |
| 12 | 볼륨으로 조명하는 투명 | Deferred에서 `TranslucentVolumePixel`의 피드백 |
| 13 | 데칼 | 데칼의 피드백 |
| 14 | 정점에서 읽은 높이 | World Position Offset으로 옮긴 판의 높이. 정점은 피드백을 적지 않으므로 늘 풀에 있는 가장 거친 페이지의 값이다. 높이가 기울기 하나인 면이라 값은 정확하다 |
| 15–19 | mip 방식 다섯 | 고른 level. `MipLevel` 칸은 `Wrap`과 직접 준 좌표도 쓴다 |

- 칸 0–7의 볼륨은 서로 다르게 돌리고 기울인다. 높이를 담는 것도 기울인다.
- 칸 10–13과 15–19는 **level을 적은 가상 텍스처**를 읽는다. 쓰는 머티리얼이 `RuntimeVirtualTextureOutputLevel`과 `MaxLevel` 노드의 값을 `Mask4`에 적는다. 피드백이 빠진 pass의 판은 거친 조상을 읽으므로 숫자가 커진다. 색만 견주면 거친 페이지도 비슷한 색이라 모른다.
- 한 pass의 페이지를 다른 pass가 대신 부르면 안 된다. 칸의 간격이 level 1 페이지보다 넓어 자동 level(1.09)의 판 가운데 페이지는 그 판만 읽는다. level 2와 3의 페이지는 칸보다 넓으므로 그 level을 읽는 판(칸 16–19)은 이웃 판과 다른 가상 텍스처를 쓴다. 겹친 투명 셋도 따로 쓴다.
- 장면 하나의 공간은 열여섯이므로(3.2절) 가상 텍스처를 열다섯으로 묶는다(종류 여덟, level 여섯, 높이 하나).

**차례.** 단계마다 볼륨 모두의 가상 텍스처가 보이고 `IsSettled`가 될 때까지 기다린 뒤 화면을 확인한다. 상한 프레임을 넘으면 통계를 적고 실패한다.

1. 압축하지 않은 가상 텍스처로 모든 칸을 본다.
2. 볼륨의 값을 압축으로 바꾼다. 칸 0–7의 차이가 압축의 상한 안이다.
3. 색과 불투명도만 내는 얼룩을 정렬 우선순위를 높여 더한다. 색은 반씩 섞이고 법선과 나머지 채널은 그대로다. `BaseColorNormalRoughness`는 sRGB로 바꾼 값끼리 섞인다(6.3절).
4. 얼룩을 옮긴다. 옛 자리가 돌아오고 새 자리가 섞인다.
5. view 밖의 판을 Radia 카드로만 찍는다. 그 자리의 자세한 페이지가 풀에 생긴다. Radia를 쓸 수 없는 장치는 건너뛰고 까닭을 적는다.
6. 기능을 끈다. 모든 칸이 비어 있는 것의 값이고, 가상 텍스처에만 그리던 물체가 주 pass에 나온다. 묶은 수가 0이고 비어 있는 것으로 묶은 수는 0이 아니다. 셰이더 형식에 픽셀 storage가 없으면 번역할 때 상수가 되므로(7.6절) 비어 있는 것의 수도 0이다. 장치가 가상 텍스처를 지원하지 않으면 이 단계만 돈다.

1의 뒤와 6의 뒤에 보기 모드(9.1.5절)로 다시 그린다. 자리 잡은 뒤의 Virtual Texture Residency는 읽는 판이 초록이고, 읽지 않는 면(배경, 칸 8과 9, 데칼 아래의 판, 정점만 읽는 판)은 회색이다. Virtual Texture Pages는 읽은 level의 색이고 페이지의 경계선이 판마다 지나간다. 기능을 끈 뒤에는 모두 회색이다. 겹친 투명 셋은 색을 더한 값이다.

1–4에서는 묶은 slot과 비어 있는 slot이 모두 0이 아님을 함께 단언한다.

**허용 차이.** 압축하지 않으면 0.02, 압축하면 0.06이다(선형 값). sRGB 8 bit와 BC1의 5 bit 끝점에서 생기는 가장 큰 오차에 여유를 둔 값이고, 장치에서 처음 재어 줄인다. 판의 가장자리와 법선 z의 부호가 바뀌는 선과 얼룩의 가장자리는 뺀다.

**에셋.** `/Game/VirtualTexture`에 종류 여덟과 adaptive 하나의 `RuntimeVirtualTexture`와 머티리얼을 둔다. `Sources/VirtualTexture/make_virtual_texture.py`가 소스와 임포트 명령을 만든다. level을 읽는 판은 파라미터 노드를 쓰고, 장면이 판마다 다른 가상 텍스처를 준다.

**하지 않는 것.** 백버퍼에서 읽는 판은 두지 않는다. 피드백은 view의 대상이 무엇이든 같은 pass가 같은 판에 적으므로 백버퍼라서 달라지는 길이 없다. 피드백 없는 permutation은 `pixelStores`가 없는 장치에서만 쓰이고, 그런 장치는 6단계만 돈다. view 둘이 피드백 하나를 나눠 쓰는 것은 단위 시험(`VirtualTextureGpu_FeedbackRowsFollowTheViews`)이 본다.
