# 머티리얼 시스템(MaterialSystem) 설계 — 6.15 글꼴 샘플 구현 세부

[목차](../README.ko.md) · [6장](README.ko.md)

### 6.15 글꼴 샘플(`FontSample`·`FontSampleParameter` — `MPQ-Font` 해소, 개정 225–228)

미리 구운 [글꼴](../../Font/16-Ft5Design.ko.md)의 페이지 텍스처를 머티리얼이 읽는 두 노드와 파라미터 종류 "font"를 정한다. `FontSignedDistance`는 문맥 값을 읽는 노드라 이미 구현되어 있고 이 절과 무관하다.

**상태: FS1–FS4의 코드와 시험을 썼다(빌드 전). 남은 것은 시험 글꼴과 머티리얼의 임포트(장면 FT), 빌드와 시험, 편집기 화면 확인이다.**

UE 근거(`Runtime/Engine/Private/Materials`):

- 노드는 `MaterialExpressions.cpp` 11975(`FontSample`)·12022(`ValidateAndGetTextureSampler`)·12093(`FontSampleParameter`)이다.
- 인스턴스 값은 `MaterialInstance.cpp` 161(`FFontParameterValue::GetValue`)·953–964(실행 파라미터 표에서 텍스처 파라미터와 한 목록)이다.
- 편집기 값은 `DEditorFontParameterValue.h`(`FontValue`·`FontPage`를 묶은 struct)이다.

#### 1. 값의 뜻

- 값은 (Font, 페이지 번호)다. 페이지 `n`은 `Font::prebaked.pages[n]`이고 `<Font 경로>_Page<n>` 패키지의 `Texture2D`다. 페이지마다 AssetId가 있으므로 번역과 쿠킹은 페이지를 보통 텍스처로 다룬다.
- **Font는 편집과 쿠킹의 값이고, 실행의 값은 페이지 텍스처다.** 머티리얼이 실행 때 쥐는 것은 고른 페이지 하나다. Font와 나머지 페이지는 함께 불러오지 않는다(UE도 노드가 에디터 데이터이고 `GetReferencedTexture`가 고른 페이지만 준다).
- 인스턴스의 override는 Font를 쥔다(3항). UE와 같고, 편집과 실행의 값이 같은 형으로 남는다. 인스턴스를 쿠킹할 때 페이지 하나로 바꾸는 방법은 쓰지 않는다.
  - **비용.** 글꼴을 바꾼 인스턴스가 하나라도 불려 있으면 그 Font의 페이지가 모두 전체 크기로 메모리에 남는다. 구운 페이지는 스트리밍하지 않는다(`PrebakedFontImporter.cpp`가 mip 하나와 `neverStream`으로 만든다, [Font 16장](../../Font/16-Ft5Design.ko.md); UE `TTFontImport.cpp` 801·981도 같다). 한글처럼 페이지가 많은 글꼴에서는 이 비용이 크다. 글꼴을 노드의 기본값으로만 쓰는 머티리얼은 고른 페이지 하나만 쥔다.
- **페이지를 고르는 규칙은 함수 하나다.** Material 모듈의 `ResolveFontPage(font, page)`가 페이지 텍스처나 거절한 까닭(글꼴 없음, Prebaked 아님, 범위 밖, 빈 칸)을 준다. 실행의 사슬 해석, 쿠킹의 값 읽기(`ReadMaterialParameterValue`), 쓰는 텍스처 목록(`MaterialUsedTextures`의 사슬), 편집기 알림이 모두 이것을 부른다.

#### 2. 참조와 번역 입력

- **역할.** `MaterialAssetReferenceRole::Font` = 14를 더하고 `LastMaterialAssetReferenceRole`을 옮긴다. 두 노드의 `font` 속성을 이 역할로 선언한다. 내용을 번역이 읽으므로 Build 의존이다(`ColorCurve`와 같다).
- **페이지 필드.** 참조 선언에 `MaterialAssetReferenceField::pageField`(페이지 번호를 담은 정수 속성의 이름)를 더한다. 역할이 Font일 때만, 그리고 반드시 준다(등록 검사). `MaterialGraphReference`와 `MaterialCookReference`에 `int32 page = 0`을 더하고, 중복 판정과 정렬에 넣는다. 같은 Font의 두 페이지를 읽는 머티리얼은 참조가 둘이다.
- **모으기.** `MaterialCookSources`가 Font 참조를 열면 사실을 기록하고, Font가 Prebaked이고 페이지가 범위 안이면 그 페이지 하나를 `Texture` 역할 참조로 이어서 연다. 그래서 `referencedTextures` 동기화, 표 번호 연결, 텍스처 사실, 스트리밍이 글꼴을 모르고 그대로 돈다.
- **사실.** `MaterialFontFacts { Guid asset; bool isPrebaked; Span<const Guid> pages; }`를 `MaterialTranslationInput::fonts`로 준다(asset 순). 비어 있는 페이지 칸은 `Guid{}`다.
- **번역 키.** 역할이 Font인 참조에만 페이지 번호, `isPrebaked`, 페이지 수, 고른 페이지의 Guid를 쓴다. 다른 머티리얼의 키는 바뀌지 않으므로 키 배치 버전과 번역 규칙 버전을 올리지 않는다.
- **페이지 텍스처의 사실은 노드 자리에서 쓴다.** 샘플러 종류와 가상 텍스처 여부가 번역 결과를 바꾸는데, 키의 의존 목록은 `Texture` 역할을 건너뛴다. 텍스처의 사실은 `CollectTextureSites`가 노드마다 쓴다. 그래서 Font 참조도 자리로 모으고, 페이지를 풀어 그 텍스처의 사실을 적는다. 파라미터 노드의 `font`와 페이지 번호는 번역에 쓰지 않는 속성으로 빠지므로, 이 자리가 유일한 기록이다. 이름 없는 파라미터와 `FontSample`은 페이지의 AssetId도 쓰고, 이름 있는 파라미터의 기본값은 사실만 쓴다(텍스처와 같은 규칙).

#### 3. 인스턴스 값

- **override 형.** `FontParameterOverride`를 MaterialSchema에서 Material 모듈로 옮긴다: `key : ParameterKey`, `font : ObjectRef<Font>`(Hard), `page : int32`. 필드는 `StructRefArray<FontParameterOverride>`가 된다. 지금 형은 AssetId만 담아 쿠킹에 Hard 간선이 없다. Material 모듈은 Font 모듈에 의존한다. Font는 Texture·AssetRuntime과 Core에만 의존하는 TextLayout을 쓰므로 순환이 없고 전용 서버에도 새 외부 라이브러리가 들어가지 않는다.
  - 저장된 옛 값은 없다. 값을 넣는 곳은 인스턴스 편집기와 Unreal 교환인데, 편집기에는 글꼴 칸이 없었고 교환은 글꼴 에셋을 가져오지 않는다.
  - `MaterialInstance`·`MaterialFunctionInstance`의 schema가 바뀌므로 두 형의 에셋은 다시 쿠킹한다.
- **해석.** `ResolveMaterialInstanceParameters`가 사슬에서 가장 가까운 유효한 override의 페이지 텍스처를 고른다. Font가 null이면 override가 아니다. 다음이면 그 override만 버리고 부모 값을 쓰며 Warning을 남긴다: Font가 Prebaked가 아님, 페이지가 범위 밖, 페이지 칸이 비었음. 재임포트로 페이지 수가 줄면 저장된 번호가 범위를 벗어날 수 있다. UE도 페이지가 null이면 부모 값으로 내려가지만(`MaterialInstanceSupport.h` 302·322) 알리지 않는다.
- **함수 인스턴스.** 함수 인스턴스의 `fontOverrides`를 텍스처처럼 합쳐 번역의 기본값으로 쓴다. `MaterialFunctionParameterOverride`에 `int32 fontPage`를 더하고 `texture`에는 Font의 Guid를 담는다. 무효한 값은 4항의 컴파일 오류다. 다만 **닿지 않는 노드의 무효한 값으로 쿠킹을 실패시키지 않는다**: 합치는 단계는 값을 그대로 넘기고, 노드를 번역할 때 검사한다. 값이 번역 키에 들므로 Font 종류의 항목에만 페이지 번호를 더 쓴다. 번역이 이 값을 찾을 때 종류는 `Font`이고, 텍스처 파라미터의 도우미를 거치지 않는다(그 도우미가 `Texture`로 다시 찾아 결과를 지운다).
  - **UE와 다른 점(결함을 고침).** UE의 번역기는 글꼴 파라미터를 `EMaterialParameterType::Texture`로 찾는다(`HLSLMaterialTranslator.cpp` 8576). 그래서 함수 인스턴스의 `FontParameterValues`는 저장되고 화면에도 보이지만 효과가 없다.

#### 4. 번역

두 노드는 같은 순서로 검사한다(UE의 순서). 오류는 모두 컴파일 오류이고 다른 페이지나 글꼴로 바꾸지 않는다.

| 순서 | 조건 | 진단 |
|---|---|---|
| 1 | 글꼴이 비었음 | `MissingInput`, `Missing input Font` |
| 2 | Font 에셋을 열 수 없거나 Font가 아님 | 텍스처 노드와 같은 "없는 에셋" 진단 |
| 3 | Prebaked가 아님 | `InvalidProperty`, `Font <id> draws its glyphs on demand, but only prebaked fonts can be sampled` |
| 4 | 페이지가 범위 밖 | `InvalidProperty`, `Font page <n> does not exist; the font has <m> pages` |
| 5 | 페이지 칸이 비었음 | `InvalidProperty`, `Font page <n> has no texture; reimport the font` |

- 5번에서 UE는 로그만 남기고 엔진 기본 텍스처를 쓴다. Rocks의 텍스처 노드는 없는 텍스처를 오류로 다루므로 여기서도 같다. 글꼴의 저장 검증(FontChecker)도 같은 상태를 `UnreadablePage`로 알린다.
- **샘플러 종류**는 페이지 텍스처에서 정한다(UE `ValidateAndGetTextureSampler`): `compressionSettings`가 `DistanceFieldFont`면 `DistanceFieldFont`, 아니면 `srgb`에 따라 `Color`나 `LinearColor`다. 그다음 보통의 샘플러 검사를 거친다. 사용자가 페이지를 노멀 맵 압축이나 가상 텍스처로 바꾸면 `SamplerMismatch`다.
- **샘플.** 좌표는 TexCoord 0, 샘플러는 텍스처 자기 것, mip은 자동이고 view mip bias를 쓰지 않는다(UE `TextureSample`의 기본 인자). 출력은 RGB·R·G·B·A이고 마스크와 거리장은 늘 A다.
- **파라미터.** 이름이 있으면 텍스처 파라미터와 같은 IR(`IrTextureSource::Parameter`, 기본 에셋은 페이지 텍스처)이다. 이름이 비면 `FontSample`과 같다. 같은 `parameterId`의 노드가 다른 페이지를 기본값으로 가지면 `ParameterConflict`다(텍스처 파라미터의 규칙).

#### 5. 쿠킹한 표와 실행

- **쿠킹한 파라미터 표에는 글꼴 파라미터를 `Texture` 종류로 적는다.** 기본값은 `referencedTextures`의 페이지 번호다. 번역과 override 찾기가 끝난 뒤 표를 합치는 자리(`MaterialCookParameterTable`의 `Merge`)에서만 바꾼다. 앞에서는 `Font` 종류와 페이지 번호를 지닌다. UE도 실행 쪽에서 글꼴 값을 텍스처 파라미터 목록에 넣는다. 그래서 `DynamicMaterialInstance::SetTexture`, 월드의 런타임 머티리얼, UI의 `MaterialBrush`, Plume이 고침 없이 글꼴 파라미터를 받는다. 실행 중에 페이지를 바꾸는 쪽(예: `TextRenderComponent`)은 페이지의 텍스처를 준다.
- **글꼴에서 온 항목이라는 표시를 남긴다.** `MaterialParameterInfo`에 `bool isFont = false`를 더한다. `TextRenderComponent`가 "이 머티리얼의 글꼴 파라미터 모두"에 페이지를 넣어야 하는데(UE `GetAllFontParameterInfo`), 종류만 보면 보통 텍스처 파라미터까지 바꾸게 된다. 목록은 `Material/MaterialFontParameters.h`의 `ListMaterialFontParameters(registry, access, material, out)`가 준다: 인스턴스면 부모를 따라 표의 주인을 찾고, 함수와 레이어 범위의 것도 함께 준다. `isFont`인데 종류가 `Texture`가 아니면 `CorruptData`다. 필드가 늘어 머티리얼을 모두 다시 쿠킹한다(셰이더는 적중한다).
- 노드 메타데이터와 편집기의 목록은 `Font` 종류 그대로다. `HasReferenceValue(Font)`는 참이다: 편집기와 쿠킹의 도우미가 이 함수로 "값이 에셋인가"를 묻는다. 쿠킹한 표에는 `Font`가 나오지 않으므로 `ValidateMaterialParameterTable`이 그 종류를 `CorruptData`로 거절하게 한다.
- 인스턴스의 글꼴 override는 `isFont`인 항목에만, 텍스처 override는 `isFont`가 아닌 항목에만 적용한다. 어긋나면 다른 종류와 같은 Warning을 남기고 버린다. 그래서 같은 키에 둘이 있어도 다투지 않는다. UE는 둘을 한 표에서 앞에서부터 찾아 텍스처가 이긴다(`MaterialInstance.cpp` 530). 노드를 텍스처 파라미터에서 글꼴 파라미터로 바꾼 뒤 남은 옛 값이 새 파라미터를 가리는 것은 분명한 결함이라 따르지 않는다. `DynamicMaterialInstance::SetTexture`는 둘 다 바꾼다.
- 쓰는 텍스처 목록(`CollectMaterialUsedTextures`)은 사슬에서 글꼴 override도 본다.

#### 6. 샘플러 종류가 다른 override

인스턴스가 색 페이지의 파라미터를 거리장 페이지로(또는 반대로) 바꾸면 번역된 샘플이 새 페이지의 채널과 맞지 않는다. 텍스처 파라미터의 규칙을 그대로 쓴다: 인스턴스 편집기가 그 칸에 까닭을 보이고, 쿠킹과 실행은 막지 않는다. 편집기는 같은 자리에서 3항의 무효한 값(Prebaked 아님, 범위 밖, 빈 칸)도 알린다. 글꼴 노드에는 저장된 샘플러 종류가 없으므로, 필요한 종류는 기본 페이지의 사실에서 4항의 규칙으로 정한다. 함수 인스턴스가 기본 글꼴을 바꿨으면 그 페이지의 것이다.

#### 7. 편집기

- 노드의 `font` 칸은 Font만 고르는 에셋 칸이다. 에셋을 고르면 `expectedClass`를 함께 쓴다.
- 인스턴스 편집기는 UE처럼 파라미터 한 행 아래에 두 자식 행 "Font Value"와 "Font Page"를 둔다(`DEditorFontParameterValue`). override 체크, 되돌리기, 복사와 붙여넣기는 두 값을 함께 다룬다. 값이 에셋인 종류의 쓰기 경로는 참조 하나만 쓰므로 글꼴은 참조와 페이지를 한 번에 쓰는 갈래를 둔다(`MaterialInstanceParameterWrite`, 함수 인스턴스 미리보기 `MaterialFunctionInstancePreview`). 함수 인스턴스가 바꾼 기본값을 보일 때 페이지도 그 값의 것이다.
- Parameters 탭에는 두 행이 이미 있다. 에셋을 그래프에 놓아 노드를 만드는 동작은 두지 않는다(UE에 없다).

#### 8. Unreal 교환

- 두 노드가 "번역하지 않는 노드"에서 빠지고 `Font`·`FontTexturePage`를 옮긴다. 인스턴스 값은 ObjectRef 경로 값이 된다.
- 글꼴 에셋의 교환은 아직 없다. 그래서 참조한 Font는 지금 늘 이번 임포트에 없다. 노드는 `Font` 칸만 버리고 `UnsupportedSetting`(detail = 노드 번호, key = `Font`) 경고를 남기며, 4항 1번 오류로 컴파일되지 않는다. 인스턴스 override는 버리고 `MissingUnrealDependency` 경고를 남긴다.
- UE Offline 글꼴과 페이지의 임포트는 글꼴 교환 단계의 몫이다([Unreal 교환 14절](../../UnrealExchange/14-Stages.ko.md) UX16a·UX16b).

#### 9. 함께 고칠 곳

- `TerrainGrassMaterialHash`: 지형 풀의 머티리얼 해시에 글꼴의 페이지 번호를 쓴다. 빠지면 페이지만 바꾼 머티리얼의 풀을 다시 만들지 않는다.
- 저장할 때의 Build 의존: 페이지의 압축 설정이 바뀌면 샘플러 종류가 달라지므로, 쿠킹 키가 페이지 텍스처까지 닿아야 한다. **Font 에셋이 자기 페이지를 Build 의존으로 선언한다**(Font 모듈의 `RegisterFontAssetHooks`, `ProductAssetHooks`가 등록). 머티리얼·함수·함수 인스턴스(`MaterialAssetHooks`)는 Font만 선언한다(개정 227).
  - 머티리얼 쪽에서 페이지를 직접 선언하지 않는 까닭: 그래프 노드가 아는 것은 Font의 AssetId뿐이라 저장하는 자리에서 페이지의 이름을 알 수 없다. 쿠킹 키는 Build 간선만 따라가고 Hard 간선은 따라가지 않는다. 함수가 바뀐 뒤에는 머티리얼에 저장된 `referencedTextures`도 늦을 수 있다.
- Font 표를 손으로 만드는 시험(`DynamicMaterialInstanceTests`, `MaterialInstanceParametersTests`)은 `Texture` 종류에 `isFont`를 켠 항목으로 바꾼다.

#### 10. 단계와 시험

| 단계 | 내용 | 시험 |
|---|---|---|
| FS1 | 2·3항: 역할 14와 `pageField`, override 형, Material→Font 의존, 인스턴스 해석, 선행 검사에서 글꼴 두 줄 제거 | 등록 검사(페이지 필드 없음·Font가 아닌 역할에 줌), override 사슬(가까운 값, null, OnDemand, 음수·큰 페이지, 빈 칸), 종류가 어긋난 override(텍스처 값을 글꼴 파라미터에, 거꾸로), 텍스처와 글꼴이 함께 있는 머티리얼에서 `ListMaterialFontParameters`가 글꼴만 줌(인스턴스를 거쳐서도, 함수·레이어 범위도), 저장과 복사 왕복, 참조자 목록 |
| FS2 | 2·4·5항: 사실, 모으기, lowering, 키, 표, 함수 인스턴스, 쓰는 텍스처 | 진단 다섯, 샘플러 셋과 불일치, 출력 다섯, 한 Font의 두 페이지, 고르지 않은 페이지가 표에 없음, 페이지 번호만 바꾼 키, 페이지 텍스처의 압축·srgb만 바꾼 키, 닿지 않는 노드의 무효한 함수 인스턴스 값, 글꼴 없는 머티리얼의 키가 그대로임(golden), 함수 인스턴스 override, `ParameterConflict`, 쿠킹한 인스턴스의 페이지 텍스처 |
| FS3 | 6·7항 편집기 | 칸과 자식 행, 되돌리기, 붙여넣기, 알림 넷, 화면 확인 |
| FS4 | 8항, 카탈로그 상태와 `MPQ-Font` 제거, Sandbox 장면(색 페이지·거리장 페이지·인스턴스 override를 CPU로 아는 답과 견줌) | 교환 묶음, 장면 |

- `FontSample`을 TODO 노드의 예로 쓰던 시험(`MaterialPendingDiagnosticTests`·`MaterialParameterLoweringTests`·`MaterialTranslatorTests`·교환 묶음의 "번역하지 않는 노드")은 FS2에서 `TextureObjectFromCollection`으로 바꾼다.
- **장면 FT**(`MaterialSceneFontSample.cpp`, 시험 콘텐츠 `/Game/FontSample`): 머티리얼을 페이지와 크기가 같은 render target에 그린다. 픽셀 가운데가 texel 가운데이므로 결과는 쿠킹한 페이지를 CPU로 푼 값과 같아야 한다. 색 페이지의 RGB, 같은 글꼴의 둘째 페이지, 거리장 페이지, 파라미터의 기본값, 인스턴스가 바꾼 다른 글꼴의 둘째 페이지를 본다. 뒤의 넷은 A, R, G + 2B를 세 채널에 담아 출력 핀을 모두 지난다. 텍스처 표는 월드의 렌더 코드와 같은 함수(`ResolveMaterialInstanceParameters`, `BuildMaterialTextureTable`)로 만든다. 페이지끼리 그림이 충분히 다른지도 본다.
- FS1과 FS2는 함께 push한다. FS1만 있으면 글꼴 override가 있는 인스턴스의 쿠킹이 진단 없이 지나간다.
