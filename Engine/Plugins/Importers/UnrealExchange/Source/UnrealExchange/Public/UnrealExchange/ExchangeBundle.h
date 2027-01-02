#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <UnrealExchange/ExchangeDiagnostic.h>

// Unreal 교환 묶음 리더다(Docs/Design/UnrealExchange 3절, 10.4절). UE 쪽 RocksExport가 쓴
// `<이름>.rxbundle/` 디렉터리의 bundle.json과 에셋 JSON을 읽어 공통 스키마(3.4·3.5절)·정렬·blob
// 참조(3.3절)를 검증하고, 에셋마다 종류별 단계(UX2–UX8)가 읽을 settings·data JSON을 넘긴다.
//
// 언제 쓰나: asset-import-unreal 명령(UX1b)이 묶음을 열 때, 시험이 손으로 만든 묶음을 검증할 때.
// 에셋 DB에는 쓰지 않는다. 경로 대응·임포트 순서는 ExchangePaths.h·ExchangeImportOrder.h다.
//
// 사용 예:
//   ExchangeBundle bundle(allocator);
//   ExchangeDiagnostics diagnostics(allocator);
//   if (auto read = ReadExchangeBundle(platform::PhysicalFileSystem(), "D:/Export/Props.rxbundle",
//                                      {}, bundle, diagnostics);
//       !read) {
//       return read; // 묶음 수준 오류 — diagnostics에 이유
//   }
//   for (const ExchangeAsset& asset : bundle.Assets()) {
//       if (asset.state == ExchangeAssetState::Ready) { /* asset.settings·asset.data */ }
//   }

namespace rocks {

// 교환 클래스다(2절 UE 클래스 이름에서 U를 뺀 것). 그 밖의 클래스는 Unsupported다.
enum class ExchangeClass : uint8 {
    Texture2D,
    TextureCube,
    Texture2DArray,
    TextureCubeArray,
    VolumeTexture,
    StaticMesh,
    Skeleton,
    SkeletalMesh,
    AnimSequence,
    Material,
    MaterialInstanceConstant,
    MaterialFunction,
    MaterialFunctionInstance,
    MaterialParameterCollection,
    PhysicalMaterial,   // 19.1절(개정 41)
    PhysicsAsset,       // 22.1절
    LandscapeGrassType, // 24.1절(개정 87)
    CurveFloat,         // 21.3절
    AnimMontage,        // 21.4절
    BlendSpace,         // 23.2절
    BlendSpace1D,
    AimOffsetBlendSpace,
    AimOffsetBlendSpace1D,
    IKRigDefinition,         // 25.2절
    IKRetargeter,            // 26.2절
    SkeletalMeshLodSettings, // 27장(UE 이름은 SkeletalMeshLODSettings)
    PhysicalMaterialMask,    // 19.4절(개정 97)
    ControlRig,              // 28.2절. UE의 두 에셋 클래스가 이 이름으로 나온다
    Unsupported
};

// 교환 클래스 이름이다(예: StaticMesh → "StaticMesh"). Unsupported·모르는 값은 "Unsupported"다.
ROCKS_UNREALEXCHANGE_API const char* ExchangeClassName(ExchangeClass type) noexcept;

// 이름에 맞는 교환 클래스다(대소문자 구분). 없으면 Unsupported다.
ROCKS_UNREALEXCHANGE_API ExchangeClass FindExchangeClass(StringView name) noexcept;

// 텍스처 5종이면 참이다.
ROCKS_UNREALEXCHANGE_API bool IsExchangeTextureClass(ExchangeClass type) noexcept;

// 머티리얼 계열(Material·MaterialInstanceConstant·MaterialFunction·MaterialFunctionInstance)이면
// 참이다.
ROCKS_UNREALEXCHANGE_API bool IsExchangeMaterialFamily(ExchangeClass type) noexcept;

// source가 Hard로 가리키는 target이 묶음·기존 에셋에 없을 때 비워 둘 수 있으면 참이다. 대상이
// 엔진 기본값으로 대신할 수 있는 클래스(텍스처 5종·머티리얼
// 계열 — Material·MaterialInstanceConstant·MaterialFunction·MaterialFunctionInstance·
// MaterialParameterCollection, 물리 재질 — 19.1절 5번, CurveFloat — 21.3절, 지형 grass 종류 —
// 24.3절, LOD 설정 에셋 — 27.2절, 물리 재질 마스크 — 19.6절)이거나, 지형 grass 종류의 메시(메시
// 없는 variety는 그리지 않을 뿐이다 — 24.3절)이거나, AnimMontage의 부모(자식은 UE가 복사해 둔
// 내용으로 독립 컴포지션이 된다 — 21.9절)거나, IK rig의 메시(미리 보기에만 쓴다
// — 25.2절)거나, Control Rig의 메시·스켈레톤·다른 rig(28.2절)다(9.3절·10.5절 8번 — 그 밖의 대상은
// MissingDependency).
ROCKS_UNREALEXCHANGE_API bool IsExchangeReplaceableTarget(ExchangeClass source,
                                                          ExchangeClass target) noexcept;

// source의 임포터가 target을 참조로 옮기면 참이다. 거짓인 의존은 임포트 순서와 누락 판정에 쓰지
// 않는다(9.3절). 의존 하나를 볼 때는 클래스만으로 모르는 경우까지 보는 IsExchangeReference를 쓴다.
// 거짓인 대상은 Unsupported와, notify 속성만 가리키고 그 속성은 버리는 AnimMontage와 Blend Space
// 넷, 애니메이션 노드의 설정이 가리키는 리타기터와 IK rig다. 리타기터가 가리키는 IK rig는
// 참이다(26.2절). Control Rig가 옮기는 참조는 메시·스켈레톤·다른 Control Rig뿐이고, Control Rig를
// 참조로 옮기는 것도 Control Rig뿐이다(28.2절).
ROCKS_UNREALEXCHANGE_API bool IsExchangeReferenceTarget(ExchangeClass source,
                                                        ExchangeClass target) noexcept;

// blob 배치다(3.3절). 앞 7개는 고정 크기 원소, 뒤 3개는 가변 길이 배치(MeshAnimationAssets
// 3.4.1절)다.
enum class ExchangeBlobLayout : uint8 {
    U8,
    U16,
    U32,
    I32,
    F16,
    F32,
    F64,
    Names,
    BoneInfluences,
    SparseVec3
};

// 배치 이름이다(예: F32 → "f32", BoneInfluences → "boneInfluences"). 정적 수명이다.
ROCKS_UNREALEXCHANGE_API const char* ExchangeBlobLayoutName(ExchangeBlobLayout layout) noexcept;

// 고정 크기 원소의 byte 수다. 가변 길이 배치는 0이다.
ROCKS_UNREALEXCHANGE_API uint32 ExchangeBlobElementBytes(ExchangeBlobLayout layout) noexcept;

// blob 참조 하나다(3.3절). 리더가 형식(hex·크기 곱·components)을 확인한 값이다.
struct ExchangeBlobRef {
    ContentHash digest{};
    uint64 bytes = 0;
    uint64 count = 0;
    uint32 components = 0;
    ExchangeBlobLayout layout = ExchangeBlobLayout::U8;
};

enum class ExchangeDependencyKind : uint8 {
    Hard,
    Soft
};

// 에셋 JSON의 의존 항목 하나다(3.5절). 문자열은 그 에셋의 JSON 문서를 가리킨다.
struct ExchangeDependency {
    StringView objectPath;
    // 대상 클래스 이름(원문)과 교환 클래스다.
    StringView className;
    ExchangeClass targetClass = ExchangeClass::Unsupported;
    ExchangeDependencyKind kind = ExchangeDependencyKind::Hard;
    // redirect를 푼 대상이 묶음에 있으면 그 에셋 번호, 없으면 ExchangeNoIndex다.
    uint32 target = ExchangeNoIndex;
};

enum class ExchangeAssetState : uint8 {
    Ready,      // 공통 스키마·blob 검증을 통과
    Failed,     // 에셋 수준 오류(진단에 이유)
    Unsupported // 범위 밖 클래스 — 에셋 JSON을 읽지 않음
};

// 묶음의 에셋 하나다. objectPath·className·file은 bundle.json 문서를, 나머지 문자열·JSON 값은
// 이 에셋의 문서를 가리킨다(묶음이 살아 있는 동안 유효).
struct ExchangeAsset {
    explicit ExchangeAsset(Allocator& allocator) noexcept
        : dependencies(allocator), blobs(allocator) {
    }

    StringView objectPath;
    StringView className;
    StringView file;
    ExchangeClass exchangeClass = ExchangeClass::Unsupported;
    ExchangeAssetState state = ExchangeAssetState::Failed;
    // Ready일 때만 채운다.
    StringView ueClass;
    JsonValue settings;
    JsonValue data;
    // 플러그인이 낸 진단 배열(3.5절 diagnostics — 항목 형식은 리더가 확인했다)이다.
    JsonValue exporterDiagnostics;
    Array<ExchangeDependency> dependencies;
    // settings·data에서 처음 나온 순서의 서로 다른 blob 참조다.
    Array<ExchangeBlobRef> blobs;
    UniquePtr<JsonDocument> document;
};

// redirect 하나다(3.4절, 문자열은 bundle.json 문서).
struct ExchangeRedirect {
    StringView from;
    StringView to;
};

// asset의 임포터가 dependency(asset의 의존 하나)를 참조로 옮기면 참이다. 임포트 순서, 누락 판정,
// 임포터에 주는 참조 목록이 모두 이것을 본다. 클래스로 정하고(IsExchangeReferenceTarget), 하나가
// 더 있다: AnimMontage의 설정 ParentAsset이 가리키는 AnimMontage도 참이다(21.9절 — 파생). 이벤트
// 속성이 가리키는 AnimMontage와 구별해야 하므로 에셋의 설정을 본다. asset은 Ready여야 한다.
ROCKS_UNREALEXCHANGE_API bool IsExchangeReference(const ExchangeAsset& asset,
                                                  const ExchangeDependency& dependency) noexcept;

// bundle.json의 exporter 항목이다.
struct ExchangeExporter {
    StringView plugin;
    StringView pluginVersion;
    StringView engineVersion;
    StringView engineCommit;
};

struct ExchangeReadOptions {
    // 참이면 읽는 동안 모든 blob 파일의 크기·BLAKE3·가변 배치를 확인한다(10.4절 12번). 거짓이면
    // 참조 형식만 보고 파일은 LoadExchangeBlob 때 확인한다.
    bool verifyBlobs = true;
    // 묶음의 JSON 파일(bundle.json + 에셋 JSON) 크기 합 상한이다(10.4절 18번). 넘는 파일부터는 읽지
    // 않는다(bundle.json이면 묶음 수준, 에셋 JSON이면 그 에셋 LimitExceeded). 시험이 줄여 쓴다.
    uint64 maxBundleJsonBytes = UnrealExchangeMaxBundleJsonBytes;
};

// 읽은 묶음이다. ReadExchangeBundle이 채우고 그 뒤로 바뀌지 않으므로 여러 스레드가 const로 함께
// 읽어도 된다. 읽기에 쓴 FileSystem은 묶음보다 오래 살아야 한다(LoadExchangeBlob이 쓴다).
class ROCKS_UNREALEXCHANGE_API ExchangeBundle {
public:
    explicit ExchangeBundle(Allocator& allocator) noexcept;

    ExchangeBundle(const ExchangeBundle&) = delete;
    ExchangeBundle& operator=(const ExchangeBundle&) = delete;

    uint32 formatVersion = 0;
    ExchangeExporter exporter;
    bool substrate = false;
    bool retainJpegFormat = false;
    // 정보용(3.4절)이다. 없으면 빈 view·무효 JsonValue다.
    StringView createdUtc;
    JsonValue environment;

    // objectPath 순(UTF-8 byte)의 에셋이다.
    Span<const ExchangeAsset> Assets() const noexcept {
        return assets_.View();
    }

    // from 순의 redirect다.
    Span<const ExchangeRedirect> Redirects() const noexcept {
        return redirects_.View();
    }

    // 묶음 디렉터리(읽을 때 준 값)다.
    StringView Directory() const noexcept {
        return directory_.View();
    }

    // objectPath가 같은 에셋 번호다(redirect를 풀지 않는다). 없으면 ExchangeNoIndex다.
    uint32 FindAsset(StringView objectPath) const noexcept;

    // objectPath가 redirect from이면 to, 아니면 objectPath 그대로다.
    StringView ResolveRedirect(StringView objectPath) const noexcept;

    // 읽기 전 상태로 되돌린다.
    void Clear() noexcept;

private:
    friend struct ExchangeBundleAccess;

    Allocator* allocator_;
    platform::FileSystem* files_ = nullptr;
    String directory_;
    UniquePtr<JsonDocument> manifest_;
    Array<ExchangeAsset> assets_;
    Array<ExchangeRedirect> redirects_;
};

// directory의 묶음을 읽어 out에 채운다. out은 먼저 비운다.
//
// 인자:
// - files: 파일 접근(시험은 메모리 파일 시스템). 묶음보다 오래 살아야 한다.
// - directory: 묶음 디렉터리(`.../Props.rxbundle`). 그 아래 상대 경로를 `/`로 붙여 연다.
// - options: blob 파일 검증 여부.
// - out: 결과. 할당은 out의 allocator로 한다.
// - diagnostics: 진단을 더한다(비우지 않는다).
//
// 반환: 묶음 수준 오류(bundle.json 읽기 실패·손상·버전·정렬·상한, 10.4절 2번)는 실패이고 out은 빈
// 상태다(CorruptBundle은 CorruptData·CapacityExceeded 또는 파일 오류, 버전은 Unsupported).
// 에셋 수준 오류는 성공이고 그 에셋이 Failed다. 할당 실패는 진단 없이 그 오류다.
ROCKS_UNREALEXCHANGE_API Result<void> ReadExchangeBundle(platform::FileSystem& files,
                                                         StringView directory,
                                                         const ExchangeReadOptions& options,
                                                         ExchangeBundle& out,
                                                         ExchangeDiagnostics& diagnostics) noexcept;

// asset 번호 에셋의 blob 참조 하나를 out에 읽는다(out은 먼저 비운다). 크기·BLAKE3·가변 배치를 다시
// 확인한다(읽기와 임포트 사이에 파일이 바뀌어도 잡는다). 실패하면 diagnostics에 CorruptBundle(asset
// 번호, 파일 Blob)을 더하고 CorruptData 또는 파일 오류를 돌려주며 out은 빈 상태다. 할당 실패는
// 진단 없이 그 오류다. const 묶음을 여러 스레드가 함께 써도 된다(diagnostics·out은 호출마다 따로).
ROCKS_UNREALEXCHANGE_API Result<void> LoadExchangeBlob(const ExchangeBundle& bundle, uint32 asset,
                                                       const ExchangeBlobRef& blob,
                                                       Array<uint8>& out,
                                                       ExchangeDiagnostics& diagnostics) noexcept;

// 에셋 JSON byte 하나를 읽어 out을 채운다(10.6절 5번 — A2f 임포터가 원본을 다시 볼 때). 검사는
// 묶음 리더의 에셋 JSON 검사와 같다(10.4절 5–9·11번 — 크기 UnrealExchangeMaxJsonBytes, 구문, 키,
// objectPath 문법, 의존, 플러그인 진단과 error, settings·data 객체, blob 참조 형식). bundle.json
// 대조만 없고 objectPath·className·exchangeClass(모르는 클래스는 Unsupported)는 문서 값이며 의존의
// target은 ExchangeNoIndex다. out의 문자열·JSON 값은 out.document를 가리킨다.
//
// 반환: 성공이면 out.state가 Ready다. 거부는 diagnostics(asset = ExchangeNoIndex, file AssetJson)에
// 이유를 더하고 그 오류(CorruptBundle은 CorruptData·CapacityExceeded, 플러그인 error 진단은
// InvalidArgument)이며 out은 Failed·빈 값이다. 할당 실패는 진단 없이 그 오류다.
//
// 사용 예(A2f 임포터):
//   ExchangeAsset asset(allocator);
//   if (auto read = ReadExchangeAssetDocument(source.bytes, allocator, asset, diagnostics); !read)
//   {
//       return context.Fail(AssetDiagnosticCode::CorruptBundle, read.Error());
//   }
ROCKS_UNREALEXCHANGE_API Result<void>
ReadExchangeAssetDocument(Span<const uint8> bytes, Allocator& allocator, ExchangeAsset& out,
                          ExchangeDiagnostics& diagnostics) noexcept;

// blob byte가 참조와 맞는지 본다(10.6절 5번): 크기, 가변 배치, BLAKE3(LoadExchangeBlob과 같은
// 검사). 실패하면 issue(null 가능)에 세부 규칙(BlobSize·BlobHash·BlobLayout)을 쓰고
// CorruptData다.
ROCKS_UNREALEXCHANGE_API Result<void> VerifyExchangeBlob(const ExchangeBlobRef& blob,
                                                         Span<const uint8> bytes,
                                                         ExchangeIssue* issue = nullptr) noexcept;

// directory 아래 blob 파일 경로(`<directory>/blobs/<앞 2자>/<64자>.bin` — 3.1절)를 out 뒤에 붙인다.
// 오류: out의 쓰기 오류(용량·할당).
ROCKS_UNREALEXCHANGE_API Result<void> AppendExchangeBlobPath(StringView directory,
                                                             const ContentHash& digest,
                                                             StringBuilderBase& out) noexcept;

// 교환 JSON의 실수 값을 읽는다(3.2절): JSON 숫자이거나 문자열 "nan"·"inf"·"-inf"다. 그 밖은
// CorruptData다. 종류별 단계가 settings·data를 읽을 때 쓴다.
//
// 사용 예:
//   double roughness = 0.0;
//   if (auto read = ReadExchangeNumber(settings.Find("Roughness"), roughness); !read) { ... }
ROCKS_UNREALEXCHANGE_API Result<void> ReadExchangeNumber(JsonValue value, double& out) noexcept;

} // namespace rocks
