# 머티리얼 시스템(MaterialSystem) 설계 — 6.15 글꼴 샘플 구현 세부

[목차](../README.ko.md) · [6장](README.ko.md)

### 6.15 글꼴 샘플(`FontSample`·`FontSampleParameter` — `MPQ-Font` 해소, 개정 225)

미리 구운 [글꼴](../../Font/16-Ft5Design.ko.md)의 페이지 텍스처를 머티리얼이 읽는 두 노드와 파라미터 종류 "font"를 정한다. `FontSignedDistance`는 문맥 값을 읽는 노드라 이미 구현되어 있고 이 절과 무관하다.

**상태: 설계. 코드는 없다.**

UE 근거(`Runtime/Engine/Private/Materials`):

- 노드는 `MaterialExpressions.cpp` 11975(`FontSample`)·12022(`ValidateAndGetTextureSampler`)·12093(`FontSampleParameter`)이다.
- 인스턴스 값은 `MaterialInstance.cpp` 161(`FFontParameterValue::GetValue`)·953–964(실행 파라미터 표에서 텍스처 파라미터와 한 목록)이다.
- 편집기 값은 `DEditorFontParameterValue.h`(`FontValue`·`FontPage`를 묶은 struct)이다.

#### 1. 값의 뜻

- 값은 (Font, 페이지 번호)다. 페이지 `n`은 `Font::prebaked.pages[n]`이고 `<Font 경로>_Page<n>` 패키지의 `Texture2D`다. 페이지마다 AssetId가 있으므로 번역과 쿠킹은 페이지를 보통 텍스처로 다룬다.
- **Font는 편집과 쿠킹의 값이고, 실행의 값은 페이지 텍스처다.** 머티리얼이 실행 때 쥐는 것은 고른 페이지 하나다. Font와 나머지 페이지는 함께 불러오지 않는다(UE도 노드가 에디터 데이터이고 `GetReferencedTexture`가 고른 페이지만 준다).
- 인스턴스의 override는 Font를 쥔다(3항). UE와 같다.

#### 2. 참조와 번역 입력

- **역할.** `MaterialAssetReferenceRole::Font` = 14를 더하고 `LastMaterialAssetReferenceRole`을 옮긴다. 두 노드의 `font` 속성을 이 역할로 선언한다. 내용을 번역이 읽으므로 Build 의존이다(`ColorCurve`와 같다).
- **페이지 필드.** 참조 선언에 `MaterialAssetReferenceField::pageField`(페이지 번호를 담은 정수 속성의 이름)를 더한다. 역할이 Font일 때만, 그리고 반드시 준다(등록 검사). `MaterialGraphReference`와 `MaterialCookReference`에 `int32 page = 0`을 더하고, 중복 판정과 정렬에 넣는다. 같은 Font의 두 페이지를 읽는 머티리얼은 참조가 둘이다.
- **모으기.** `MaterialCookSources`가 Font 참조를 열면 사실을 기록하고, Font가 Prebaked이고 페이지가 범위 안이면 그 페이지 하나를 `Texture` 역할 참조로 이어서 연다. 그래서 `referencedTextures` 동기화, 표 번호 연결, 텍스처 사실, 스트리밍이 글꼴을 모르고 그대로 돈다.
- **사실.** `MaterialFontFacts { Guid asset; bool isPrebaked; Span<const Guid> pages; }`를 `MaterialTranslationInput::fonts`로 준다(asset 순). 비어 있는 페이지 칸은 `Guid{}`다.
- **번역 키.** 역할이 Font인 참조에만 페이지 번호, `isPrebaked`, 페이지 수, 고른 페이지의 Guid를 쓴다. 다른 머티리얼의 키는 바뀌지 않으므로 키 배치 버전과 번역 규칙 버전을 올리지 않는다. 페이지 텍스처의 사실은 그 텍스처의 `Texture` 참조가 쓴다.

#### 3. 인스턴스 값

- **override 형.** `FontParameterOverride`를 MaterialSchema에서 Material 모듈로 옮긴다: `key : ParameterKey`, `font : ObjectRef<Font>`(Hard), `page : int32`. 필드는 `StructRefArray<FontParameterOverride>`가 된다. 지금 형은 AssetId만 담아 쿠킹에 Hard 간선이 없다. Material 모듈은 Font 모듈에 의존한다. Font는 Texture·AssetRuntime과 Core에만 의존하는 TextLayout을 쓰므로 순환이 없고 전용 서버에도 새 외부 라이브러리가 들어가지 않는다.
  - 저장된 옛 값은 없다. 값을 넣는 곳은 인스턴스 편집기와 Unreal 교환인데, 편집기에는 글꼴 칸이 없었고 교환은 글꼴 에셋을 가져오지 않는다.
  - `MaterialInstance`·`MaterialFunctionInstance`의 schema가 바뀌므로 두 형의 에셋은 다시 쿠킹한다.
- **해석.** `ResolveMaterialInstanceParameters`가 사슬에서 가장 가까운 유효한 override의 페이지 텍스처를 고른다. Font가 null이면 override가 아니다. 다음이면 그 override만 버리고 부모 값을 쓰며 Warning을 남긴다: Font가 Prebaked가 아님, 페이지가 범위 밖, 페이지 칸이 비었음. 재임포트로 페이지 수가 줄면 저장된 번호가 범위를 벗어날 수 있다. UE는 null 텍스처를 넘겨 대체 텍스처를 그린다.
- **함수 인스턴스.** 함수 인스턴스의 `fontOverrides`를 텍스처처럼 합쳐 번역의 기본값으로 쓴다. `MaterialFunctionParameterOverride`에 `int32 fontPage`를 더하고 `texture`에는 Font의 Guid를 담는다. 무효한 값은 4항의 컴파일 오류다. 값이 번역 키에 들므로 Font 종류의 항목에만 페이지 번호를 더 쓴다.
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

- **쿠킹한 파라미터 표에는 글꼴 파라미터를 `Texture` 종류로 적는다.** 기본값은 `referencedTextures`의 페이지 번호다. UE도 실행 쪽에서 글꼴 값을 텍스처 파라미터 목록에 넣는다. 그래서 `DynamicMaterialInstance::SetTexture`, 월드의 런타임 머티리얼, UI의 `MaterialBrush`, Plume이 고침 없이 글꼴 파라미터를 받는다. 실행 중에 페이지를 바꾸는 쪽(예: `TextRenderComponent`)은 페이지의 텍스처를 준다.
- 노드 메타데이터와 편집기의 목록은 `Font` 종류 그대로다. `HasReferenceValue(Font)`는 참이다: 편집기와 쿠킹의 도우미가 이 함수로 "값이 에셋인가"를 묻는다. 쿠킹한 표에는 `Font`가 나오지 않으므로 `ValidateMaterialParameterTable`이 그 종류를 `CorruptData`로 거절하게 한다.
- 인스턴스의 글꼴 override는 `Texture` 종류의 표 항목에 적용한다. 같은 키의 텍스처 override와 글꼴 override가 한 인스턴스에 함께 있으면 글꼴이 이긴다(UE는 둘을 한 표에 넣고 글꼴을 뒤에 넣는다).
- 쓰는 텍스처 목록(`CollectMaterialUsedTextures`)은 사슬에서 글꼴 override도 본다.

#### 6. 샘플러 종류가 다른 override

인스턴스가 색 페이지의 파라미터를 거리장 페이지로(또는 반대로) 바꾸면 번역된 샘플이 새 페이지의 채널과 맞지 않는다. 텍스처 파라미터의 규칙을 그대로 쓴다: 인스턴스 편집기가 그 칸에 까닭을 보이고, 쿠킹과 실행은 막지 않는다. 편집기는 같은 자리에서 3항의 무효한 값(Prebaked 아님, 범위 밖, 빈 칸)도 알린다.

#### 7. 편집기

- 노드의 `font` 칸은 Font만 고르는 에셋 칸이다. 에셋을 고르면 `expectedClass`를 함께 쓴다.
- 인스턴스 편집기는 UE처럼 파라미터 한 행 아래에 두 자식 행 "Font Value"와 "Font Page"를 둔다(`DEditorFontParameterValue`). override 체크, 되돌리기, 복사와 붙여넣기는 두 값을 함께 다룬다.
- Parameters 탭에는 두 행이 이미 있다. 에셋을 그래프에 놓아 노드를 만드는 동작은 두지 않는다(UE에 없다).

#### 8. Unreal 교환

- 두 노드가 "번역하지 않는 노드"에서 빠지고 `Font`·`FontTexturePage`를 옮긴다. 인스턴스 값은 ObjectRef 경로 값이 된다.
- 글꼴 에셋의 교환은 아직 없다. 그래서 참조한 Font는 지금 늘 이번 임포트에 없고, 텍스처와 같은 규칙으로 `MissingUnrealDependency` 경고를 남긴다. 노드는 4항 1번 오류로 컴파일되지 않고, 인스턴스 override는 버린다.
- UE Offline 글꼴과 페이지의 임포트는 글꼴 교환 단계의 몫이다([Unreal 교환](../../UnrealExchange/README.ko.md)에 남은 일로 적는다).

#### 9. 단계와 시험

| 단계 | 내용 | 시험 |
|---|---|---|
| FS1 | 2·3항: 역할 14와 `pageField`, override 형, Material→Font 의존, 인스턴스 해석, 선행 검사에서 글꼴 두 줄 제거 | 등록 검사(페이지 필드 없음·Font가 아닌 역할에 줌), override 사슬(가까운 값, null, OnDemand, 음수·큰 페이지, 빈 칸), 저장과 복사 왕복, 참조자 목록 |
| FS2 | 2·4·5항: 사실, 모으기, lowering, 키, 표, 함수 인스턴스, 쓰는 텍스처 | 진단 다섯, 샘플러 셋과 불일치, 출력 다섯, 한 Font의 두 페이지, 고르지 않은 페이지가 표에 없음, 페이지 번호만 바꾼 키, 글꼴 없는 머티리얼의 키가 그대로임(golden), 함수 인스턴스 override, `ParameterConflict`, 쿠킹한 인스턴스의 페이지 텍스처 |
| FS3 | 6·7항 편집기 | 칸과 자식 행, 되돌리기, 붙여넣기, 알림 넷, 화면 확인 |
| FS4 | 8항, 카탈로그 상태와 `MPQ-Font` 제거, Sandbox 장면(색 페이지·거리장 페이지·인스턴스 override를 CPU로 아는 답과 견줌) | 교환 묶음, 장면 |

- `FontSample`을 TODO 노드의 예로 쓰던 시험(`MaterialPendingDiagnosticTests`·`MaterialParameterLoweringTests`·`MaterialTranslatorTests`·교환 묶음의 "번역하지 않는 노드")은 FS2에서 `TextureObjectFromCollection`으로 바꾼다.
- FS1과 FS2는 함께 push한다. FS1만 있으면 글꼴 override가 있는 인스턴스의 쿠킹이 진단 없이 지나간다.
