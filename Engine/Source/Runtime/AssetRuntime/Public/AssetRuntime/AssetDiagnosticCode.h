#pragma once

#include <Base/Types.h>

namespace rocks {

// 에셋 진단 코드다(Docs/Design/AssetSystem 4.6절). API는 Result의 ErrorCode로 실패를 알리고,
// 그 실패가 에셋 쪽 어떤 분류인지는 이 코드로 따로 준다(ErrorCode 하나로는 "손상"과 "더 새 버전"을
// 가를 수 없다). 원본 오류 코드는 AssetDiagnostic::error에 그대로 남긴다.
//
// 이 목록은 코드의 이름을 쓰는 .cpp와 Private·Tests 헤더만 include한다. 공개 헤더는
// AssetDiagnostic.h의 전방 선언을 쓰고 "진단 없음"을 {}로 적는다. 그래야 코드를 하나 더할 때 이름을
// 쓰는 파일만 다시 컴파일된다(AssetSystem 4.6.1절, 정책 검사 diagnostic-code-list).
//
// 여기 값은 진단 이름과 1:1이다. 메시 너겟 헤더가 경고를 번호로 저장하므로 새 코드는 맨 끝에만
// 더하고 순서를 바꾸지 않는다(캐시에 남은 너겟의 경고가 다른 이름으로 읽힌다).
//
// A1이 내는 것은 패키지·매니페스트·로드 쪽(CorruptPackage·UnsupportedVersion·NewerVersion·
// MissingDependency·TypeMismatch·IncompatibleCook·UnpackagedReference·UnsupportedCycle)이고,
// 나머지는 A2–A5가 같은 이름표를 쓴다.
// 메시 코드는 MeshSource 모듈(MA1)과 MeshTools 빌드(MA2a·MA5a)가 MeshDiagnostic::code로, 스켈레톤
// 코드는 Animation 모듈(MA4a)이 SkeletonDiagnostic::code로, 클립 코드는 Animation 모듈(MA6a)이
// ClipDiagnostic::code로 낸다. Unreal 교환 코드는 엔진 플러그인 UnrealExchange(UX1a)가
// ExchangeDiagnostic::code로 낸다.
enum class AssetDiagnosticCode : uint16 {
    None,
    // 식별·경로
    DuplicateAssetId,
    DuplicatePath,
    CaseCollision,
    InvalidPath,
    MissingFile,
    UnregisteredFile,
    // 참조
    TypeMismatch,
    MissingDependency,
    UnsupportedCycle,
    UnpackagedReference,
    // 패키지·저장
    CorruptPackage,
    UnsupportedVersion,
    NewerVersion,
    ExternalModification,
    NotDurable,
    // 에셋 너겟·쿠킹
    CorruptEntry,
    IncompatibleCook,
    NeverCookReferenced,
    // 쿠킹 쓰기가 이벤트 바인딩을 쓸 수 없다(Docs/Design/EventReflection.ko.md ED24 — 미해결
    // 레코드나 EditorOnly 함수를 가리키는 바인딩, section = Objects, detail = 이유 1 EditorOnly
    // 함수·2 미해결)
    EventBindingNotCookable,
    // 콘텐츠 서명(ContentSigning.ko.md 7절 — A1f): 서명 봉투를 신뢰할 수 없다(모르는 키·낮은
    // contentVersion·다른 scope·서명 불일치 — AssetDiagnostic::section이 ContentEnvelopeField)
    ContentNotTrusted,
    // 메시(Docs/Design/MeshAnimationAssets 11절 — MA1 원본 메시와 MA2a 빌드가 내는 것)
    InvalidMeshData,
    NonFiniteAttribute,
    UvOutOfRange,
    NonNormalizedWeights,
    TooManyInfluences,
    MaterialSlotFallback,
    NegativeBuildScale,
    // 스킨 메시 빌드(Docs/Design/MeshAnimationAssets 6.5절 — MA5a): 정보 InfluencesTrimmed, 경고
    // MissingInfluences.
    InfluencesTrimmed,
    MissingInfluences,
    // 단순 충돌(Docs/Design/MeshAnimationAssets 4.8절 — MA3a): 오류 InvalidCollisionData, 임포터
    // 경고 UnsupportedCollisionShape.
    InvalidCollisionData,
    UnsupportedCollisionShape,
    // 임포트·설정(4.6절 — MA2a 메시 빌드가 처음 낸다)
    UnsupportedSetting,
    InvalidSetting,
    // 애니메이션(Docs/Design/MeshAnimationAssets 6.4·11절 — MA4a 스켈레톤이 내는 것)
    InvalidSkeletonData,
    SkeletonMismatch,
    // 클립(Docs/Design/MeshAnimationAssets 7.5절 — MA6a): 오류 InvalidClipData, 경고
    // UnknownBoneTrack, 임포터 경고 EventPropertiesDropped.
    InvalidClipData,
    UnknownBoneTrack,
    EventPropertiesDropped,
    // Unreal 교환 묶음(UnrealExchange 10.3·10.4절 — UX1a 리더·경로 대응·순서): 오류
    // CorruptBundle·UnsupportedBundleVersion·UnrealPathTooLong·UnrealPathCollision, 경고
    // UnknownField·UnsupportedAsset·MissingUnrealDependency, 정보 UnrealPathRenamed. 종류별
    // 임포트(10.6절·4.6절 — UX2b): 오류 UnsupportedSourceLayout(다층·UDIM·위도경도 큐브 원본), 경고
    // GammaMismatch(원본 층 감마와 SRGB·bUseLegacyGamma 설정이 다름 — 설정을 따른다). 메시
    // 임포트(5.5절 — UX3b): 경고 UnrealNameNormalized(메시 원본 속성 이름·Name 값을 NFC로 바꿨다 —
    // detail = 바뀐 수).
    CorruptBundle,
    UnsupportedBundleVersion,
    UnknownField,
    UnsupportedAsset,
    UnrealPathRenamed,
    UnrealPathTooLong,
    UnrealPathCollision,
    MissingUnrealDependency,
    UnsupportedSourceLayout,
    GammaMismatch,
    UnrealNameNormalized,
    // 감시 갱신(AssetSystem 7.1절 16 — A2d3): 감시 루트(Content)가 사라졌다(색인을 비우고
    // 다시 나타나면 전체 검색).
    RootLost,
    // 별칭(AssetSystem 4.3절, 7.1절 17 — A2e1): 경고 AliasResolved(옛 경로를 별칭으로
    // 풀었다)· AliasInUse(prune이 만료 항목의 텍스트 사용을 찾아 남겼다)·AliasSearchTruncated(prune
    // 검색이 상한에 닿아 아무것도 지우지 않았다), 오류 CorruptAliasTable(Config/AssetAliases.json
    // 형식 위반).
    AliasResolved,
    AliasInUse,
    AliasSearchTruncated,
    CorruptAliasTable,
    // 삭제(AssetSystem 7.1절 17 — A2e3): 다른 패키지가 대상을 참조한다(디스크 참조자 —
    // InvalidArgument, 열린 패키지의 메모리 참조 — Busy, related = 첫 참조자).
    ReferencedBy,
    // 고아 출력(7.1절 17 — A2e4, 경고): 참조 기록의 owner가 이 출력을 소유하지 않는다.
    OrphanedOutput,
    // 임포트 원본(AssetSystem 4.5·4.6절, 7.1절 18 — A2f): 원본 파일·루트가
    // 없음(MissingSource), 원본 내용이 기록과 다름(SourceChanged — 상태), 원본·원본 루트 표를
    // 읽거나 해석하지 못함 (InvalidSource), 원본 형식을 받는 임포터가
    // 없음(UnsupportedSourceFormat), 원본이 어느 루트 아래도 아니라 절대 경로로
    // 기록함(AbsoluteSourcePath — 경고).
    MissingSource,
    SourceChanged,
    InvalidSource,
    UnsupportedSourceFormat,
    AbsoluteSourcePath,
    // 임포트·설정(4.6절, 7.1절 18 — A2f): 등록 임포터가 기록보다 새 버전(ImporterOutdated — 상태),
    // 임포트 옵션 값·역할이 잘못됨(InvalidImportOption), 옵션도 설정도 아닌 이름(UnknownProperty).
    ImporterOutdated,
    InvalidImportOption,
    UnknownProperty,
    // 쿠킹 verify(AssetSystem 10.2절 결정 12 — A4e1): 처리기가 너겟 적중 없이 다시 만든
    // 결과가 적중 결과와 byte가 다르다(오류 — 키가 입력을 다 담지 않았거나 처리기가 비결정적이다).
    NuggetMismatch,
    // 클래스 기본값(RuntimeClassMetadata 'A5c 지문 연결'): 클래스의 기본값 레코드를 만들 수
    // 없다(타입 계약 위반 — 비결정 생성자·non-null 참조 기본값 등, related = 그 TypeId). 그
    // 클래스를 쓰는 대상의 cookKey 오류, 쓰는 대상이 없으면 쿠킹 보고서 경고다(다시 쿠킹으로 풀리지
    // 않는다 — UnsupportedVersion과 나눈다).
    InvalidClassDefaults,
    // 텍스처 원본(AssetSystem 12.2·12.9절 — A5e 디코더): 손실 원본 형식(LossySource — 오류, JPEG
    // 밖의 손실 형식), sRGB가 아닌 색 표시(NonSrgbSource — 경고, 변환하지 않는다), 버린 추가
    // 채널(IgnoredSourceChannels — 경고, detail = 버린 수).
    LossySource,
    NonSrgbSource,
    IgnoredSourceChannels,
    // 텍스처 원본(AssetSystem 12.10절 — A5f 디코더): 버린 원본 mip(IgnoredSourceMips — 경고,
    // detail = slice당 버린 mip 수 — mip 0만 쓴다), 버린 추가 이미지(IgnoredSourceImages — 경고,
    // detail = 버린 수 — TIFF 다음 IFD·EXR 다른 part).
    IgnoredSourceMips,
    IgnoredSourceImages,
    // 텍스처 빌드(AssetSystem 12.13절 — A5i): SRGB를 무시함(SrgbIgnored — 경고, 선형 데이터 종류나
    // float 출력의 SRGB on), Address Wrap인 PreserveBorder(PreserveBorderWithWrap — 경고).
    SrgbIgnored,
    PreserveBorderWithWrap,
    // 쿠킹 너겟(AssetSystem 12.14절 — A5j): 같은 키에 다른 값이 이미 있다(NuggetConflict — 경고,
    // 처리기 비결정성·키 누락 진단, 9절 Put 판정. 이번 결과를 쓰고 기존 항목은 둔다).
    NuggetConflict,
    // 텍스처 원본 묶음(AssetSystem 12.14절 A5j2): 원본 재구성이 원본을 비웠다(SourceCleared — 경고,
    // Volume 원본 2D·타일이 원본을 만들지 못함, UE와 같이 비우고 알린다).
    SourceCleared,
    // 사운드 원본(AudioSystem 3.36.2절 — AU4): 모르는 chunk를 건너뛰었다(IgnoredSourceChunks —
    // 경고, detail = 건너뛴 chunk 수).
    IgnoredSourceChunks,
    // 텍스처 압축 형식(AssetSystem 12.17절 TD11·TD12 — TC2): 고른 압축 형식의 인코더가 아직 없어
    // 대체했다(EncoderUnavailable — 경고, detail = 원래 PixelFormat 번호), 프로필 backend가 고른
    // 형식을 샘플링 보장하지 않아 대체했다(PlatformFormatFallback — 경고, detail = 바꾸기 전
    // PixelFormat 번호).
    EncoderUnavailable,
    PlatformFormatFallback,
    // 커브 에셋(Docs/Design/CurveAssets 5.1·5.3절 — CA3·CA4): 임포트가 원본의 행·항목 하나 또는
    // 행의 칸 일부를 건너뛰었다(CurveImportRowSkipped — 경고, detail = CSV 물리 줄 번호 또는 JSON
    // 배열 원소 번호, 1부터), 쿠킹이 커브 표의 모드가 쓰지 않는 맵을 비웠다(CurveTableUnusedRows —
    // 경고, 쿠킹 진단 setting = 버린 행 수).
    CurveImportRowSkipped,
    CurveTableUnusedRows,
    // 머티리얼 쿠킹(Docs/Design/MaterialSystem 12.8절 MS3c — MAS8): 번역이 오류를 냈다
    // (MaterialTranslationFailed — 오류, detail = 첫 오류의 MaterialDiagnosticCode 번호, related =
    // 진단이 가리키는 에셋 — 함수일 수 있다. 노드·문구는 쿠킹 보고서 경고 목록으로 간다).
    MaterialTranslationFailed,
    // 머티리얼 쿠킹(12.8절 MS3d — MAS10): 참조 필드(referencedTextures·parameterCollections)가
    // 그래프와 어긋났다(MaterialReferencesOutOfSync — 오류, related = 빠진 에셋, 다시 저장), 번역
    // 의존이 모은 참조 밖이다(MaterialDependencyUndeclared — 오류, related = 그 에셋, 노드 참조
    // 선언 결함), 번역 경고(MaterialTranslationWarning — 경고, 쿠킹 진단 setting =
    // MaterialDiagnosticCode 번호, related = 진단 에셋), 셰이더 묶음 원천이 셰이더 집합을 찾지도
    // 다시 만들지도 못했다(MaterialShaderSetMissing — 오류), 엔진 기본 머티리얼이 형식의 머티리얼
    // pass 타입 × 정점 입력 조합을 다 갖추지 못했다(MaterialDefaultIncomplete — 오류, setting =
    // 프로필 형식 번호, MaterialSystem 11.3절 EC3), 머티리얼 하나의 셰이더 job 수가 프로필 상한을
    // 넘었다(MaterialShaderJobsOverLimit — materialShaderJobError 초과는 오류,
    // materialShaderJobWarning 초과는 경고, setting = job 수(u32 포화), MaterialSystem 12.8절
    // MS3e·MAS13).
    MaterialReferencesOutOfSync,
    MaterialDependencyUndeclared,
    MaterialTranslationWarning,
    MaterialShaderSetMissing,
    MaterialDefaultIncomplete,
    MaterialShaderJobsOverLimit,
    // 텍스처 빌드(AssetSystem 12.18 TP3): Downscale 값이 적용 조건(NoMipmaps·Texture2D)을 못 맞춰
    // 쓰지 않았다(DownscaleIgnored — 경고, detail = 이유: 1 mip 있음, 2 Texture2D 아님).
    DownscaleIgnored,
    // `/Engine` 패키지가 `/Game` 객체를 참조한다(오류 — 엔진 콘텐츠는 어느 프로젝트에도 들어가야
    // 한다, AS 4.7절 5. asset = 저장 패키지, related = 참조 대상).
    CrossMountReference,
    // Unreal 교환 머티리얼 그래프(UnrealExchange 8.7절 14번): 번역 못 한 노드(닿지 않아 뺐으면
    // 경고, 닿으면 변환 실패), 같은 이름 파라미터의 기본값 차이, 같은 이름·다른 종류
    // 파라미터(실패), parameterId를 바꾼 경우.
    UntranslatedMaterialNode,
    ParameterDefaultConflict,
    ParameterKindConflict,
    ParameterIdCollision,
    // 텍스처 쿠킹(AssetSystem 12.5.1절 7 SC2): `MipLoadOptions` = OnlyFirstMip인 Texture2D의 쿠킹
    // 상위 mip이 2의 거듭제곱이 아니라 mip을 줄이지 않았다(경고 — UE 쿠킹 경고와 같다).
    OnlyFirstMipIgnored,
    // 텍스처 쿠킹(AssetSystem 21.1 7 OP3): 그룹 DuplicateNonOptionalMips가 켜져 있지만 스트리밍
    // mip이 패키지 안이라 선택 payload에 사본을 만들지 않았다(경고 — 사본은 스트리밍 mip을
    // sidecar로 옮길 때 만든다).
    NonOptionalMipsNotDuplicated,
    // Unreal 교환 머티리얼(UnrealExchange 8.8절 8번): UE가 그 모드에서 읽지 않는 출력 칸이 이어져
    // 있어 잇지 않았다(경고 — Substrate가 꺼진 프로젝트의 FrontMaterial, Substrate 모드의 옛 표면
    // 핀).
    InactiveMaterialPin,
    // Unreal 교환 머티리얼(UnrealExchange 8.8절 9번 4): Substrate 트리의 연산 수(15) 또는
    // 깊이(48)가 UE 한도를 넘어 UE·Rocks 번역 모두 컴파일하지 않는 머티리얼이다(임포트 실패 —
    // Unsupported). detail은 위 32비트가 연산 수, 아래 32비트가 깊이다.
    SubstrateLimitExceeded,
    // 저장(Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.3절): Soft 참조 값이 본문을
    // 값으로 담는 대표 에셋(레벨 — AssetTypeHooks::valueGraphRepresentative) 안 객체 경로를
    // 가리킨다 (오류 — World 객체는 export가 아니라 풀리지 않는다. World 객체 참조는
    // SoftEntityId다). related는 그 대상 에셋이다.
    WorldObjectSoftReference,
    // 사운드 원본(AudioSystem 3.56.4절 — AU10e2 IR 임포트, 경고): 표본이 [−1, 1] 밖이다
    // (SourceSamplesOutOfRange — detail = |peak| × 1000, u32 포화), 손실 원본의 앞 지연(priming)을
    // 디코더가 자르지 못했다(SourcePrimingUnknown — detail = 원본 codec 번호, LAME tag 없는 MP3).
    SourceSamplesOutOfRange,
    SourcePrimingUnknown,
    // Unreal 교환 인스턴스 override(UnrealExchange 8.7절 14번 UX4b1b3b1 4): 이름·종류가 맞는
    // 파라미터가 부모 닫힘에 없어 옮기지 못했다(경고 — UE도 쓰이지 않는 override를 남긴다).
    // detail은 위 32비트가 UE override 배열 번호, 아래 32비트가 원소 번호다.
    UnmatchedParameterOverride,
    // Unreal 교환 머티리얼 결과 2번(UnrealExchange 8.9절 10번 UX6b2 5, 경고): 번역하지 못한
    // 머티리얼을 구운 표면으로 바꿨다. detail은 위 32비트가 종류(0 결과 2번이 됨, 1 shading model을
    // 바꿈, 2 이어진 출력 칸을 버림, 3 인스턴스가 굽지 않음), 아래 32비트가 그 값이다.
    MaterialBakedFallback,
    // Unreal 교환 머티리얼 재임포트(UnrealExchange 8.9절 10번 UX6b3, 경고): 결과(1 번역·2 구운
    // 표면·3 엔진 기본 머티리얼)가 바뀌었다. detail은 위 32비트가 옛 결과 번호(모르면 0), 아래
    // 32비트가 새 결과 번호다. 이 머티리얼을 부모로 쓰는 인스턴스는 다시 임포트해야 한다.
    MaterialResultChanged,
    // 레벨 복제(Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.2절 LP7, 경고): 사본
    // 본문의 SoftEntityId 값이 사본의 Actor도 아니고 entityLevels 행도 없다(지워진 같은 Level
    // Actor 또는 대상 레벨을 모르는 다른 Level 값 — detail = 값 수). 원본 레벨이 함께 상주하면 옛
    // 값이 원본 Actor로 풀릴 수 있다. 스트리밍 레벨 쿠킹에서는 저장할 때 찾지 못한 prefab 노드를
    // 가리키는 참조가 있다는 뜻이다(Docs/Design/WorldStreaming/03-Cook.ko.md 3.1절 — 수는 로그).
    UnresolvedEntityReference,
    // 레벨 저장 검증(Docs/Design/LevelPackage/06-World.ko.md 6.4절 — World LevelDiagnosticCode의
    // 같은 이름 값, 오류): 다른 Level·World 밖 객체를 Object 참조로 가리킨다(LD6), LevelScript 둘
    // 이상·levelScript가 이 Level의 Actor가 아님(LD5), 비EditorOnly 객체의 부착 부모·root·강한
    // 참조가 EditorOnly 클래스 객체다(쿠킹에서 사라진다), 펼친 프리팹 소속 객체를 행으로 담을 수
    // 없는 자리(Map·Set 항목 안)의 weak로 가리킨다(Docs/Design/Prefab 14.8절). 편집기 저장과 쿠킹이
    // 낸다(쿠킹 본문 로드 위반은 CorruptPackage).
    CrossLevelReference,
    DuplicateLevelScript,
    LevelScriptNotInLevel,
    EditorOnlyAttachment,
    EditorOnlyRoot,
    EditorOnlyStrongReference,
    ExpandedPrefabReference,
    // SoundGraph 쿠킹(AudioSystem 3.57.18절 AU10f4a): 문서를 컴파일하지 못했다(오류 — detail = 첫
    // Error 진단 코드, SoundGraphDiagnosticCode 또는 GI 번호), oneShot인데 OnFinished가 이어지지
    // 않았다(SoundGraphNoFinish — 경고, UE OneShot interface 경고와 같은 뜻).
    SoundGraphCompileFailed,
    SoundGraphNoFinish,
    // 프리팹 원형(Docs/Design/Prefab 3.11·11.7절, 모두 오류): 노드 정보가 본문 NodeTable과 다르다,
    // NodeGuid가 0이거나 겹친다, 원형에 저장할 수 없는 노드(Transient·Deprecated 클래스·Level
    // 파생·Actor가 아닌 root·Outer 있는 root — 저장 입력의 variant·중첩 모양 위반도 이
    // 코드, 15.12절)다, 원형 밖 World 참조(강한·weak·이벤트 바인딩 대상·SoftEntityId)다, 저장 본문·
    // 부분 그래프 단위의 노드 수가 MaxPrefabNodes를 넘거나 펼친 노드 합이 MaxPrefabInstanceNodes를
    // 넘는다(16.38.1절 E2 — 중첩 인스턴스 수가 MaxPrefabNestedInstances를 넘는 것도 이 코드).
    PrefabNodeTableMismatch,
    PrefabDuplicateNodeGuid,
    PrefabUnsaveableNode,
    PrefabExternalReference,
    PrefabNodeLimit,
    // 프리팹 spawn(Docs/Design/Prefab 3.11·12.8절, 오류): 인스턴스 Transform과 원형 root relative의
    // 합성이 shear라 Transform으로 나타낼 수 없다(Unsupported).
    PrefabTransformShear,
    // 프리팹 인스턴스 override(Docs/Design/Prefab/10-Pf4Override.ko.md 13.9절·3.11절): 고아
    // 항목(대상 노드·경로가 없다), 값 형식이 다르다, 노드 타입 버전이 달라 검토가 필요하다, 추가
    // 노드의 부모가 없다, 같은 Actor 안 이름이 겹친다 — 편집기는 진단만, Cooked는
    // InvalidArgument(이름 겹침은 추가 InvalidArgument·전파 진단). 삭제한 노드를 가리키는 값(경고 —
    // 값은 null), 선언 subobject·유일 루트 삭제(InvalidArgument), 집합 한도(CapacityExceeded),
    // 경로·형식 위반(InvalidArgument), 저장물의 편집 위치 위반(편집기 진단·Cooked
    // InvalidArgument).
    PrefabOverrideOrphaned,
    PrefabOverrideTypeMismatch,
    PrefabOverrideNeedsReview,
    PrefabAddedNodeParentMissing,
    PrefabNodeNameConflict,
    PrefabReferenceToRemovedNode,
    PrefabRemoveNotAllowed,
    PrefabOverrideLimit,
    PrefabOverridePathInvalid,
    PrefabEditScopeViolation,
    // 에디터 저장(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.6절, 오류): 대상 파일이
    // 사라졌거나 바뀌어 아직 읽지 않은 bulk를 저장할 수 없다(StaleHandle — section Bulk, detail =
    // 읽지 않은 수).
    LostBulk,
    // 자동 저장 복구(19.9절 7, 오류): 원래 파일 상태가 자동 저장 때와 다르다(그 뒤 다른 경로로
    // 저장됨·지워짐·새 패키지가 저장됨 — StaleHandle). 항목을 남긴다(새 파일을 낡은 사본으로 덮지
    // 않는다).
    StaleAutosave,
    // 프리팹 variant·중첩(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.3절, 모두 오류):
    // 기준·중첩 사슬이 자기에게 돌아온다(편집 InvalidArgument·로드 CorruptPackage), 기준 사슬
    // 길이·중첩 깊이 한도 초과(CapacityExceeded), 기준·중첩 prefab이 없다(MissingDependency),
    // 본문에서 중첩 노드로 가는 참조 행 한도 초과(CapacityExceeded).
    PrefabCycle,
    PrefabDepthExceeded,
    PrefabMissingBase,
    PrefabMissingNested,
    PrefabCrossReferenceLimit,
    // 프리팹 Apply to source(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.28·16.29절): 추가 노드가 같은
    // NodeGuid의 원형 노드에 흡수되었다(정보 — 그 노드에 추가 Record를 적용했다), 추가 Actor가 안쪽
    // 층으로 옮겨 Entity가 바뀌었다(경고 — 고칠 수 없는 SoftEntityId 참조가 있을 수 있다. 비Actor는
    // 참조가 소유 Actor·이름이라 내지 않는다), 고른
    // 항목·인스턴스 상태를 원형에 올리지 않았다(경고 — 분류가 올림이 아니거나 수집이 기록하지 못한
    // 상태).
    PrefabAddedNodeAbsorbed,
    PrefabAddedNodeAddressChanged,
    PrefabApplySkipped,
    // 프리팹 주소 별칭(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 — 오류): 한 override 집합의
    // 두 원형 노드 주소가 별칭으로 같은 노드를 가리킨다(뒤 주소의 항목은 검토로 남는다).
    PrefabAliasCollision,
    // 프리팹 쿠킹(16.37.2절 C7, 경고): Hard 의존 닫힘이 예산(PrefabCookHardDependencyBudget)을
    // 넘는다(detail = 닫힘 에셋 수).
    PrefabDependencyBudget,
    // 쿠킹 레벨 배치(16.37.3절 PF8b, 오류): 배치 기록 baseRevision이 쿠킹 prefab 원형 revision과
    // 다르다(UnsupportedVersion — 다시 쿠킹해야 한다).
    PrefabCookedRevisionMismatch,
    // 스킨 메시 천 쿠킹(Docs/Design/ClothSimulation 8.9절 — CX2b, 모두 경고, detail = 천 번호):
    // Rocks가 시뮬레이션하지 않는 설정 칸이 켜져 있다(ClothFeatureUnsupported — 천마다 한 번), 천이
    // 쓰는 본 이름이 메시에 없어 본 0을 썼다(ClothBoneMissing — UE RefreshBoneMapping), 영향 하나
    // 매핑이 퇴화 원천 삼각형을 만나 0 칸을 남겼다(ClothMappingDegenerate — 그 정점은 sim 정점 0에
    // 붙는다).
    ClothFeatureUnsupported,
    ClothBoneMissing,
    ClothMappingDegenerate,
    // 레벨 저장 검증의 WorldSettings 규칙(Docs/Design/WorldSettings 4.2절 — World
    // LevelDiagnosticCode의 같은 이름 값, 오류): WorldSettings 없음, 둘째 이후 WorldSettings, 첫
    // WorldSettings가 actors 0번이 아님. 편집기 저장·쿠킹·Tryout 복제가 낸다(쿠킹 본문 로드 위반은
    // CorruptData).
    MissingWorldSettings,
    DuplicateWorldSettings,
    WorldSettingsNotFirst,
    // WidgetAsset 쿠킹 검증(Docs/Design/UiToolkit/51-Ut5Completion/51.09-Ug5Design.ko.md — 오류):
    // WidgetAsset::Compile이 실패했다(detail = RUI 진단 코드 번호, 코드가 없는 실패는 0).
    InvalidWidgetAsset,
    // 레벨 저장 검증의 LD18(Docs/Design/LevelScript 11.8절 — World LevelDiagnosticCode의 같은 이름
    // 값, 오류): 레벨 스크립트의 Component가 PrimitiveComponent다. 편집기 저장·쿠킹이 낸다(Tryout
    // 복제는 같은 검사를 로그로 남기고, 쿠킹 본문 로드 위반은 CorruptData다).
    LevelScriptCollider,
    // 스킨 메시 임포트의 천 경고(Docs/Design/MeshAnimationAssets 6.7.3절 6·UnrealExchange 20.2절):
    // 천 lodMap을 메시 LOD 수로 자르며 쓰던 칸을 버렸다(ClothLodMapTrimmed — detail = 천 번호),
    // 천의 physics asset을 찾지 못해 비웠다(ClothPhysicsAssetMissing — detail = 천 번호, 천은 충돌
    // 없이 돈다).
    ClothLodMapTrimmed,
    ClothPhysicsAssetMissing,
    // 쿠킹 처리기의 색인 태그 대조(Docs/Design/Ignis 14.6.9절 IG1c2 — 경고): 색인 태그가 패키지
    // 자료와 맞지 않아 쿠킹 판정이 보수적으로 됐다(예: 태그가 없어 빼야 할 라이트맵 텍스처가 쿠킹
    // 대상이 됨, related = 그 의존). 다시 저장하면 사라진다.
    StaleIndexTags,
    // 쿠킹 대상 계산(Docs/Design/Localization 6.5절 "LZ5d2b 구현 규칙" LZ5d2c — 오류): 언어별 에셋
    // 판을 둘 수 없는 형식(쿠킹 처리기 AcceptsLocalizedVariants가 거짓 — Prefab·레벨)의 판이다
    // (asset = 판, related = 원본).
    LocalizedVariantTypeNotSupported,
    // 정적 메시 빌드의 라이트맵 UV 배치(Docs/Design/Ignis 14.7.2절 — 경고): 배치가 실패해 결과
    // 채널을 쓰지 않았다(MeshIssue::LightmapUvPackFailed — index = 실패 사유, count = chart 수).
    // 빌드는 성공한다(UE와 같다).
    LightmapUvPackFailed,
    // 정적 메시 라이트맵 설정 제약(Docs/Design/Ignis 14.7.3절 — 경고):
    // EnforceStaticMeshLightmapRestrictions가 lightMapResolution·lightMapCoordinateIndex를 고쳤다
    // (바뀐 필드마다 하나, detail = StaticMeshLightmapField — 옛 값·새 값은 담지 않는다). 임포트·
    // 쿠킹·굽기 추출이 낸다.
    LightmapSettingAdjusted,
    // 레벨 저장 검증의 스트리밍 설정 규칙(Docs/Design/WorldStreaming 2.1절 — World
    // LevelDiagnosticCode의 같은 이름 값, 오류): 켠 WorldSettings::streaming의 격자·층 값이 규칙에
    // 어긋난다. 편집기 저장·쿠킹이 낸다.
    InvalidStreamingSettings,
    // 스트리밍 레벨 쿠킹의 진단이다(Docs/Design/WorldStreaming 3.9절).
    // 오류: 저장한 스트리밍 행이 본문과 다르다. 레벨을 다시 저장한다.
    StreamingDescriptorsStale,
    // 오류: 서로 가리키는 Actor 묶음이 격자에 놓기에 너무 크거나 멀다.
    StreamingCellTooLarge,
    // 경고: 묶음 안 공간 로드·층·격자가 달라 하나로 맞췄다.
    StreamingClusterFixed,
    // 경고: 배치한 에셋이 레벨을 저장한 뒤 바뀌어 저장한 bounds와 참조가 낡았을 수 있다.
    StreamingPlacementStale,
    // 경고: Actor가 고른 격자가 맵에 없어 주 격자를 쓴다.
    StreamingUnknownGrid,
    // 경고: Actor의 층이 맵 층 목록에 없어 무시한다(related = 층 에셋).
    StreamingUnknownLayer,
    // 메시 재임포트가 LOD를 다룬 경고다(Docs/Design/MeshEditor 10장 MXD19 — detail = 재임포트 전
    // LOD 번호): 따로 넣은 LOD가 파일이 준 같은 번호의 LOD로 바뀌었다(ImportedLodReplaced), 남길
    // 스킨 LOD의 정점이 묶인 본이 새 메시에 없어 그 LOD를 뺐다(KeptLodDropped).
    ImportedLodReplaced,
    KeptLodDropped,
    // 임포트 문서가 가리키는, 없어도 되는 원본 파일이 없어 그것 없이
    // 임포트했다(Docs/Design/MeshEditor 10.12절 5 — detail = 문서가 가리킨 순서의 번호, 경로는
    // 로그).
    MissingSourceIgnored,
    // 임포트 문서가 가리키는 파일이 없어, 이름이 다른 옛 기록의 파일을 썼다(Docs/Design/MeshEditor
    // 10.12절 5 — detail = 문서가 가리킨 순서의 번호, 두 경로는 로그).
    RecordedSourceUsed,
    // SoundGraph 쿠킹(Docs/Design/AudioSystem 3.60a.3절 — 오류): 에셋의 참조 배열에 문서나 그것이
    // 부르는 Patch가 쓰는 에셋이 빠져 컴파일하지 못했다(related = 빠진 에셋, detail = 컴파일 진단
    // 코드). Patch를 고친 뒤 그래프를 다시
    // 저장하지 않은 경우다. 그래프를 열어 다시 저장하면 된다.
    SoundGraphReferencesOutOfSync,
    // Plume 시스템 쿠킹(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md 8.22.12절
    // PU5h3b2): 컴파일이 Error를 냈다(PlumeSystemCompileFailed — 오류, detail = 첫 Error 메시지의
    // PlumeCompileMessageCode 번호, 문구는 로그), 컴파일 Warning(PlumeSystemCompileWarning — 경고,
    // 쿠킹 진단 setting = 메시지 code 번호).
    PlumeSystemCompileFailed,
    PlumeSystemCompileWarning,
    // Plume cutout 굽기(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.4절 PU6b —
    // 둘 다 경고, related = cutout 텍스처 에셋): 텍스처 원본 형식을 굽지 못해 기본 사각형을 썼다
    // (PlumeCutoutUnsupportedFormat — setting = TextureSourceFormat 값), 볼록 껍질을 만들지 못한
    // 프레임이 있어 그 프레임은 기본 사각형을 썼다(PlumeCutoutDegenerateHull — setting = 그런
    // 프레임 수).
    PlumeCutoutUnsupportedFormat,
    PlumeCutoutDegenerateHull,
    // 애니메이션 컴포지션(Docs/Design/AnimationComposition 4.3절): 쿠킹과 로드의 규칙 위반
    // (InvalidAnimationComposition — 오류), 규칙을 어긴 컴포지션을 임포트함
    // (AnimationCompositionNotPlayable — 경고, detail = 어긴 항목의 번호, 규칙 이름은 로그).
    InvalidAnimationComposition,
    AnimationCompositionNotPlayable,
    // Plume Mesh LOD 값 쿠킹(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.2절
    // PU7d1 — 경고, setting = 메시 원소 번호, binding 이름은 로그): 원소의 지금 lodMode가 쓰는 LOD
    // binding이 시스템이 기록한 static int 변수를 가리키지 않아 binding 기본값을 썼다.
    PlumeMeshLodBindingUnresolved,
    // GameFeatureData 쿠킹 검증(Docs/Design/ModularGameplay 6.3절 — 오류): 빈 action, 쿠킹이 빼는
    // 클래스의 action, action 자신의 데이터 검사 실패다(이유는 로그). 게임에서 그 기능을 켤 수
    // 없다.
    InvalidGameFeatureData,
    // AbilityEffect 쿠킹 검증(Docs/Design/Abilities 3.6절 — 오류): 없는 수치·태그·커브 행, 서로
    // 맞지 않는 칸처럼 적용할 수 없는 효과다(이유는 로그). 게임도 그 효과를 읽지 않는다.
    InvalidAbilityEffect,
    // TagEffectTable 쿠킹 검증(Docs/Design/Abilities 5.7절 — 오류): 빈 항목, 없는 태그, 뗄 수 없는
    // 효과처럼 쓸 수 없는 테이블이다(이유는 로그). 게임도 그 테이블을 읽지 않는다.
    InvalidTagEffectTable,
    // AbilityDefinition 쿠킹 검증(Docs/Design/Abilities 6.1절 — 오류): 없는 클래스나 태그, 클래스에
    // 넣을 수 없는 parameters처럼 쓸 수 없는 능력 정의다(이유는 로그). 게임도 그 능력을 주지
    // 않는다.
    InvalidAbilityDefinition,
    // AbilityInputMap 쿠킹 검증(Docs/Design/Abilities 6.7절 — 오류): 없는 액션이나 태그처럼 쓸 수
    // 없는 능력 입력 표다(이유는 로그). 게임도 그 표를 읽지 않는다.
    InvalidAbilityInputMap,
    // AbilityKit 쿠킹 검증(Docs/Design/Abilities 11.2.1절 — 오류): 없는 능력이나 겹친 수치
    // 묶음처럼 줄 수 없는 목록이다(이유는 로그). 게임도 그 에셋을 읽지 않는다.
    InvalidAbilityKit,
    // AbilityCue 쿠킹 검증(Docs/Design/Abilities 8.5절 — 오류): 빈 태그, 없는 태그, 틀린 항목처럼
    // 낼 수 없는 연출이다(이유는 로그). 게임도 그 연출을 읽지 않는다.
    InvalidAbilityCue,
    // 같은 태그를 맡은 연출 에셋이 또 있다(Docs/Design/Abilities 8.5절 — 오류). related는 그
    // 에셋이다. 쿠킹하는 쪽마다 이 진단을 받는다.
    DuplicateAbilityCueTag,
    // Polyte 쿠킹(Docs/Design/Polyte 3.6절). 모두 경고이고 앞의 둘은 메시를 보통 메시로 쿠킹한다.
    // 한 cluster에 섹션이 지나치게 많이 모였다.
    PolyteTooManyMaterials,
    // page나 계층이 지나치게 많거나(setting 0) 위치를 격자에 담을 수 없게 크다(setting 1).
    PolyteTooLarge,
    // 가장 거친 단계의 cluster가 지나치게 많이 남았다. 떨어진 조각이 많아 멀리서도 삼각형이 줄지
    // 않는 메시다(setting = cluster 수).
    PolyteUnreducible,
    // Plume 포트 객체 쿠킹(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.6절 PU8c2):
    // 실행이 쓰는 노드의 기본값 표 원소가 규칙을 어겼다(PlumePortDefaultInvalid — 오류, detail =
    // PlumePortDefaultIssueKind 값, related = 주인 에셋 id — 이미터 사본이면 slot id), User 포트
    // 매개변수 객체가 없거나 class가 다르다(PlumeUserPortParameterInvalid — 오류, detail 1 = null,
    // 2 = class 다름), 실행이 쓰지 않는 시스템·이미터 표 원소가 규칙을 어겼다
    // (PlumePortDefaultUnused — 경고, setting = PlumePortDefaultIssueKind 값).
    PlumePortDefaultInvalid,
    PlumeUserPortParameterInvalid,
    PlumePortDefaultUnused,
    // 애니메이션 블렌드(Docs/Design/AnimationBlend 3.2절): 쿠킹과 로드의 규칙 위반
    // (InvalidAnimationBlend — 오류), 규칙을 어긴 블렌드를 임포트함(AnimationBlendNotPlayable —
    // 경고, detail = 어긴 항목의 번호, 규칙 이름은 로그).
    InvalidAnimationBlend,
    AnimationBlendNotPlayable,
    // 애니메이션 그래프의 쿠킹(Docs/Design/AnimationGraph 13.10절 — 모두 오류): 스켈레톤을 고르지
    // 않았다, 에셋의 참조 배열이 문서와 맞지 않는다(related = 빠진 에셋 — 다시 저장하면 고쳐진다),
    // 컴파일하지 못했다(detail = 첫 오류 진단의 코드 — AnimationGraphDiagnosticCode나 GI 번호).
    AnimationGraphNoSkeleton,
    AnimationGraphReferencesOutOfSync,
    AnimationGraphCompileFailed,
    // 쿠킹 게시(Docs/Design/SparksRelease.ko.md 4.2절 — 오류): PrimaryAsset이나 prefab이 Hard
    // 의존으로 함께 상주시키는 패키지 크기의 합이 프로파일 hardDependencyBudgetKb를 넘었다(asset =
    // 그 에셋, related = 폐포에서 가장 큰 에셋 — 크기와 목록은 로그).
    HardDependencyBudgetExceeded,
    // 원본 LOD가 하나도 없는 정적·스킨 메시를 LOD 없이 쿠킹했다(Docs/Design/MeshAnimationAssets
    // 5.5.2절 5, 6.7.2절 — 경고, 막 만든 빈 에셋은 오류가 아니다).
    EmptyMesh,
    // 스킨 메시 재임포트의 경고다(Docs/Design/MeshEditor 17.10절 MX9f3 — detail = LOD 번호): 새
    // 원본의 위상이 달라, 파일에서 따로 넣은 morph target을 뺐다.
    ImportedMorphDropped,
    // Plume 렌더러 정보 포트 쿠킹(Docs/Design/Plume/09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md
    // 9.14.6절 — 오류): 포트 사본이 이 시스템 활성 slot 고른 판의 렌더러가 아닌 렌더러를 가리킨다
    // (detail = 포트 근원 번호, related = 시스템 에셋 id).
    PlumePortRendererOutsideSystem,
    // 빌드할 때 굽는 변위의 경고다(Docs/Design/Polyte 9.8.4절): trimRelativeError가 0이라 밀지
    // 않았다(setting 0), 높이 그림의 sRGB가 켜져 있어 머티리얼이 읽는 값과 다르다(1), 삼각형이
    // 너무 많아 목표에 이르기 전에 멈췄다(2).
    PolyteDisplacement,
    // 쿠킹한 레벨이나 prefab에 콘텐츠 해시가 없거나, 갖지 않을 타입에 있다(쿠킹 처리기나 게시의
    // 결함이다 — 오류, Docs/Design/GameNetworking 6.69절). 그대로 게시하면 서버와 클라이언트가
    // 서로 다른 콘텐츠를 알아채지 못한다.
    InvalidContentHash,
    // 물리 재질 마스크 임포트의 경고다(Docs/Design/PhysicsModule 14.12절 — detail = 텍셀 수): 여덟
    // 색이 아닌 텍셀이 있다. 그 자리는 머티리얼의 물리 재질을 쓴다.
    UnknownMaskColors,
    // 컨트롤 rig를 컴파일하지 못했다(Docs/Design/ControlRig 8.9절 — 오류, detail = 첫 오류 진단의
    // 코드 — ControlRigDiagnosticCode나 GI 번호, 진단은 모두 로그).
    ControlRigCompileFailed,
    // Unreal 교환 Control Rig(Docs/Design/UnrealExchange 28.9절, 경고): 옮기지 못한 노드다
    // (UntranslatedRigNode — detail = 까닭 번호 ExchangeRigNodeProblem, 노드와 그래프의 이름은
    // 로그에 남는다). 이벤트에서 닿는 노드를 옮기지 못해 이벤트의 실행 줄을 끊었다(RigDisabled —
    // rig는 입력 자세를 그대로 낸다. detail = 닿는 노드 가운데 옮기지 못한 것의 수).
    UntranslatedRigNode,
    RigDisabled,
    // Unreal 교환 Control Rig의 재임포트(28.5절, 경고): 옮긴 rig와 멈춘 rig 사이가
    // 바뀌었다(RigResultChanged — detail = 옛 번호 << 32 | 새 번호, 옮긴 rig 1, 멈춘 rig 2). 앞
    // 임포트 뒤에 고친 그래프를 재임포트가 바꿨다(RigGraphReplaced). 다시 임포트한 rig를 쓰는 rig가
    // 컴파일되지 않는다(RigUserBroken).
    RigResultChanged,
    RigGraphReplaced,
    RigUserBroken,
    // 글꼴(Docs/Design/Font 14.4·14.5절): 쿠킹이 거부한 Font·FontFace(InvalidFontAsset — 오류, 어긴
    // 규칙은 로그), 글꼴 파일의 확장자가 내용과 다름(FontExtensionMismatch — 경고, detail =
    // text::FontFileKind 값), 재임포트에서 하위 face가 줄어듦(FontFaceCountReduced — 경고, detail =
    // 새 수), 거리장을 만들 수 없는 하위 face(FontFaceNotScalable — 경고, detail = 하위 face 번호),
    // 미리 구울 문자로 이름을 대고 고른 것이 글꼴에 없음(FontCharactersMissing — 경고, detail = 수.
    // 문자는 로그 — 16.4절).
    InvalidFontAsset,
    FontExtensionMismatch,
    FontFaceCountReduced,
    FontFaceNotScalable,
    FontCharactersMissing,
    // Plume 렌더러 쿠킹 제외(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md
    // 10.19.4절): 저장 칸 resolvedStaticEnabled가 거짓인데 컴파일 값이 참이거나 풀리지 않는다
    // (PlumeRendererStaticValueStale — 오류, detail = slot 번호 << 32 | 렌더러 번호), 저장 칸이
    // 참이거나 비었는데 컴파일 값이 거짓이다(PlumeRendererStaticValueOutdated — 경고, 렌더러는
    // 남는다, setting = slot 번호 << 16 | 렌더러 번호), 저장 태그가 쿠킹에서 뺀다고 한 의존이 남는
    // 객체에서 참조된다(PlumeCookOutTagStale — 오류, related = 그 의존 id, 다시 저장하면 고쳐진다),
    // 뺀 렌더러를 가리킨 참조를 null로 썼다(PlumeRendererExcludedReferences — 경고, setting = 그
    // 수). 문구는 영어 로그로 남는다.
    PlumeRendererStaticValueStale,
    PlumeRendererStaticValueOutdated,
    PlumeCookOutTagStale,
    PlumeRendererExcludedReferences,
    // Polyte 메시의 쿠킹 경고 둘이다(Docs/Design/Polyte 3.6·11.3절 — 수는 로그). 조립 메시에서
    // 부품의 붙임이 거친 단계로 합쳐지지 않아 멀리서도 부품마다 그린다(PolyteAssemblyPart, setting
    // = 부품 번호. 0xFFFFFFFF면 아주 작은 부품이 지나치게 많아 메시에 굽지 못했다). 대체 메시를
    // 설정대로 만들지 못했다(PolyteFallbackLimited, setting = 남긴 삼각형의 비율, %. 조립 메시가
    // 너무 커서 상한까지 줄였을 때다. 0이면 모두 없어져 원본을 그대로 쓴다).
    PolyteAssemblyPart,
    PolyteFallbackLimited,
    // 미리 구운 글꼴의 임포트가 On Demand인 Font를 거부했다(Docs/Design/Font 17.6절 — 오류). 구운
    // 자료를 쓰지 않는 글꼴이라 종류를 Prebaked로 바꾼 뒤에 굽는다.
    FontNotPrebaked,
    // 쿠킹한 결과에 대상의 게임이 모르는 플러그인 타입이 들었다(오류 — Docs/Design/BuildTargets
    // 3.15절 BD66, related = AssetId{TypeId}). 에셋과 플러그인의 이름은 영어 로그로 남는다.
    TypeNotInGame,
    // 레벨 쿠킹이 쓴 HLOD 굽기 결과가 지금 레벨과 다르다(경고, 쿠킹 설정 failOnStaleHlod면 오류 —
    // Docs/Design/Hlod 5.4절, related = HLOD 자료). HLOD를 다시 구우면 없어진다.
    HlodOutOfDate,
    // Plume 시스템 override 매개변수 컬렉션 인스턴스(Docs/Design/Plume/12-GameplayIntegration/
    // 12.12-Pu11a2CollectionRuntime.ko.md 12.12.10절): 규칙을 어겼다(PlumeCollectionOverrideInvalid
    // — 오류, detail = PlumeCollectionOverrideIssueKind 값 3 collection 없음·4 같은 컬렉션 둘·5
    // 자기 패키지의 에셋이 아님, related = 없음), 원소를 건너뛰었다(PlumeCollectionOverrideUnused —
    // 경고, setting = 1 빈 원소·2 읽지 않는 컬렉션). 번호·이름은 로그에 있다.
    PlumeCollectionOverrideInvalid,
    PlumeCollectionOverrideUnused,
    // Plume 포트 쿠킹 검사가 찾은 문제다(경고 — Docs/Design/Plume/12-GameplayIntegration/
    // 12.15-Pu11c1ChannelPorts.ko.md 12.15.9절 PUD600, setting = 포트 class의 검사 종류 번호). 포트
    // 이름과 까닭은 영어 로그에 있다.
    PlumePortCookWarning
};

// 공개 헤더의 {}가 "진단 없음"이라는 약속이다.
static_assert(AssetDiagnosticCode{} == AssetDiagnosticCode::None);

} // namespace rocks
