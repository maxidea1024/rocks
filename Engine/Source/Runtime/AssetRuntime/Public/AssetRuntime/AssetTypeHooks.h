#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/PackageAssetRemap.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageTags.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ObjectRegistry.h>

// 에셋 타입 hook 표다(Docs/Design/AssetSystem 7.1절 15, 16.2절 — A2c1). 에디터 저장이 대표
// 에셋에 hook을 불러 Tags 섹션(태그 — UE UObject::GetAssetRegistryTags 대응)과 Build 의존(16.2절
// DependencyDeclarer)을 만든다. 런타임은 쓰지 않는다(쿠커 A4가 Build hook을 쓴다). 에셋 서비스는
// 설정을 바꾼 뒤(임포트·재임포트·asset-set) 설정 정규화 hook을 부른다(UE
// UTexture::ValidateSettingsAfterImportOrEdit 대응 — Docs/Design/AssetSystem 12.12절).
//
// 조회: 대표 에셋 타입에서 base 사슬(TypeSchema::baseType)을 따라 가장 가까운 등록 hook 하나를
// 부르고, hook은 CallBase로 그 위의 등록 hook을 부를 수 있다(UE Super::GetAssetRegistryTags —
// 하위 타입이 부모 태그를 끄거나 바꿀 수 있다).
//
// 사용 예(타입 모듈 등록 — 등록 handle을 모듈 수명 동안 쥔다):
//   Result<void> TextureTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
//       if (auto base = context.CallBaseTags(sink); !base) { return base; }
//       return sink.Add("Texture.Format", "BC7");
//   }
//   auto registration =
//       table.Register(GeneratedType<Texture2D>::Id(), {&TextureTags, nullptr, nullptr});
//
// 스레드: 등록·조회는 한 스레드에서 한다(에디터 Registry 소유 스레드).
namespace rocks {

class AssetDuplicateGroup;
class AssetTypeHookTable;
class TypeRegistry;

// 태그를 모은다. (키, 값) UTF-8 byte 순으로 두고 같은 쌍은 하나로 합친다. Write가 Tags Record
// byte(PackageTags 값 스키마)를 만든다.
class ROCKS_ASSETRUNTIME_API AssetTagSink {
public:
    explicit AssetTagSink(Allocator& allocator) noexcept : tags_(allocator) {
    }

    // 복제 저장의 태그다: AddAsset이 source(원본 id)를 self(사본 id)로, remap(from 오름차순 —
    // PackageAssetRemap.h)에 있는 id를 그 사본 id로 바꿔 낸다(writer가 import·Soft 값을 바꾸는
    // 규칙과 같다 — 태그는 쓰기 전에 원본 필드에서 모으므로 여기서 바꾼다). remap은 sink보다 오래
    // 산다.
    AssetTagSink(Allocator& allocator, AssetId source, AssetId self,
                 Span<const PackageAssetRemap> remap) noexcept
        : tags_(allocator), source_(source), self_(self), remap_(remap) {
    }

    // 오류: 빈 키·키 256 byte 초과·값 4 KiB 초과·잘못된 UTF-8 InvalidArgument, 할당 실패. 파생 에셋
    // 태그의 접두사(DerivedAssetTagPrefix)로 시작하는 키도 InvalidArgument다(AddDerivedAsset을
    // 쓴다).
    Result<void> Add(StringView key, StringView value) noexcept;

    // 값이 에셋인 태그를 더한다(값 = 36자 소문자 id). 에셋 id를 값으로 내는 hook은 Add가 아니라
    // 이것을 쓴다 — 묶음 복제에서 함께 복사한 에셋의 사본 id로 바뀐다.
    //
    // 사용 예: sink.AddAsset("PreviewMesh", asset.previewMesh.asset);
    //
    // 오류: null id InvalidArgument, Add의 오류.
    Result<void> AddAsset(StringView key, AssetId asset) noexcept;

    // 이 패키지가 쓰는 파생 에셋의 레시피를 태그로 더한다(Docs/Design/AssetSystem 24.2절). 쿠커가
    // 이 태그를 읽어 그 에셋을 만들고 이 패키지와 함께 쿠킹한다. 원본 id는 AddAsset과 같은
    // 규칙으로 사본 id가 된다. 같은 레시피는 하나로 합친다.
    //
    // 사용 예: sink.AddDerivedAsset({"TerrainMaterial", material, "0:grass,1:rock"});
    //
    // 오류: CheckDerivedAssetRecipe의 오류, 태그 값 상한 초과 InvalidArgument, 할당 실패.
    Result<void> AddDerivedAsset(const DerivedAssetRecipeView& recipe) noexcept;

    Span<const PackageTag> Tags() const noexcept {
        return tags_.View();
    }

    // 모은 태그의 Tags Record byte다(없으면 빈 byte). 오류: WritePackageTags의 오류.
    Result<Array<uint8>> Write(Allocator& allocator) const noexcept;

private:
    // 태그에 적을 id다: 원본 자신은 사본 id, 함께 복제한 에셋은 그 사본 id.
    AssetId Shown(AssetId asset) const noexcept;
    Result<void> Insert(StringView key, StringView value) noexcept;

    Array<PackageTag> tags_;
    AssetId source_{};
    AssetId self_{};
    Span<const PackageAssetRemap> remap_;
};

// Build 의존을 모은다. AssetId 순으로 정렬하고 같은 id는 하나로 합친다.
class ROCKS_ASSETRUNTIME_API AssetDependencySink {
public:
    explicit AssetDependencySink(Allocator& allocator) noexcept : dependencies_(allocator) {
    }

    // 오류: null id InvalidArgument, 할당 실패.
    Result<void> Add(AssetId asset) noexcept;

    // Dependencies 항목(종류 Build — PackageWriteOptions::extraDependencies에 넣는다)이다.
    Span<const PackageDependencyEntry> Dependencies() const noexcept {
        return dependencies_.View();
    }

private:
    Array<PackageDependencyEntry> dependencies_;
};

// 원본 재구성을 부른 까닭이다(12.14절 A5j2).
enum class AssetSourceRebuildCause : uint8 {
    // asset-set — 대입·되돌린 필드(assignedFields)에 묶음 필드가 있을 때만 다시 만든다.
    Edit,
    // asset-new — Edit와 같고, 팩토리 기본 원본(Volume 1×1)을 둘 수 있다.
    New,
    // 원소 재임포트 전파 — assignedFields는 비고, 묶음 필드가 ChangedSource를 가리킬 때만 지금 값
    // 그대로 다시 복사한다(Volume 타일을 다시 정하지 않는다 — UE UReimportTextureFactory).
    Propagate,
    // 에디터 패키지 열기(12.14절 A5j2c — UE PostLoad) — assignedFields는 비고 ChangedSource는
    // null이다. 다른 에셋에서 원본을 굽는 타입이 낡은 저장 원본을 다시 굽는다(지금 원본과 같으면
    // 쓰지 않는다 — 낡지 않은 패키지가 dirty가 되지 않게).
    Open
};

// 원본 재구성 hook이 서비스에 닿는 길이다(Docs/Design/AssetSystem 12.14절 A5j2 — EditorPackageSet이
// 구현한다). hook 호출 동안만 유효하다.
class AssetSourceRebuildSink {
public:
    // object가 속한 패키지(outermost)의 bulk raw byte다(열린 패키지의 bulk 저장소 — 손상·외부 변경
    // 확인). span은 sink가 살아 있는 동안 유효하다. 오류: 빈 ref InvalidArgument, 그 패키지가 열려
    // 있지 않거나 bulk가 없음 NotFound, 저장소 읽기의 오류(진단은 Fail로 낸다).
    virtual Result<Span<const uint8>> ReadBulk(ObjectHandle object,
                                               const BulkDataRef& ref) noexcept = 0;

    // hook 대상 패키지에 저장 전 bulk로 더하고 그 ref를 준다(raw는 소비된다). 오류: 저장소의 오류.
    virtual Result<BulkDataRef> AddBulk(Array<uint8>&& raw) noexcept = 0;

    // hook 대상 에셋에 ImportRecord가 있는지다(파일로 임포트한 에셋 — 12.14절 임포트한 배열 보호).
    virtual bool HasImportRecord() const noexcept = 0;

    // 부른 까닭과, Propagate일 때 재임포트한 원소의 대표 에셋이다(그 밖은 null).
    virtual AssetSourceRebuildCause Cause() const noexcept = 0;
    virtual ObjectHandle ChangedSource() const noexcept = 0;

    // 진단을 남기고 error로 실패한다(hook은 이 값을 그대로 돌려준다).
    virtual Result<void> Fail(AssetDiagnosticCode code, ErrorCode error,
                              uint64 detail) noexcept = 0;

    // 경고를 남긴다. 오류: 할당 실패.
    virtual Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept = 0;

    // hook이 대상 객체를 처음 쓰기 직전에 부른다(AddBulk는 객체를 쓰는 것이 아니라 앞뒤가 상관없다,
    // 여러 번 불러도 된다). 열린 채 재임포트가 여기서 대상의 옛 값을 기록한다(Docs/Design/
    // MeshEditor 10.10절 3). 실패하면 객체를 쓰지 않고 그 오류를 그대로 돌려준다.
    virtual Result<void> BeforeWrite() noexcept = 0;

    // hook이 대상의 원본(또는 묶음 칸)을 실제로 다시 썼음을 알린다(서비스가 전파 대상 중 바뀐 것만
    // 정규화·저장한다 — 12.14절).
    virtual void MarkRebuilt() noexcept = 0;

protected:
    ~AssetSourceRebuildSink() = default;
};

// 복제 사본의 대표 에셋에만 다른 칸 값이다(Docs/Design/Prefab/26-Pf7fDuplicate.ko.md 16.34.2절 D7
// — prefab 복제가 사본 nodeInfo·contentRevision을 바꾼다, UE PostDuplicate 대응). 복제 쓰기가
// writer 전에 원본 대표 객체에 Write를 부르고, 쓰기의 모든 출구에서 Restore를 부른다(Write가
// 성공했을 때만 — 실패한 Write는 아무것도 바꾸지 않아야 한다). 그래서 메모리 원본은 쓰기 동안만
// 바뀐다. 복제는 Write 뒤에 태그·Build 의존 hook을 다시 불러 사본 값으로 만든다(제자리 문구
// 재발급은 다시 부르지 않는다 — 그 hook이 보는 칸을 바꾸지 않는다).
// 값은 ObjectRegistry::ResolveForWrite로, 참조는 Registry 참조 API로 쓴다 — 트랜잭션 기록·통지·
// dirty·편집 세대를 만들지 않는다(EditorCopyFields와 같다. 다른 점은 Restore가 성공한 Write 뒤에만
// 불린다는 것이다).
//
// 사용 예(옛 값을 받아 두고 Move로 맞바꾼다 — Restore가 할당하지 않게):
//   class CopyFields final : public AssetDuplicateFields {
//       Result<void> Write(...) noexcept override { ... swap(asset.table, table_) ... }
//       void Restore(...) noexcept override { ... swap back ... }
//   };
//   auto fields = UniquePtr<AssetDuplicateFields>(...);
//   return sink.ReplaceFields(Move(fields));
class AssetDuplicateFields {
public:
    virtual ~AssetDuplicateFields() = default;

    // 대표 에셋 asset에 사본 칸 값을 쓴다. 오류는 복제의 오류다(아무것도 쓰지 않는다).
    virtual Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle asset) noexcept = 0;

    // Write가 쓴 것을 되돌린다(실패하지 않는다). 되돌리지 못하면 원본 메모리가 사본 값을 지닌 채
    // dirty도 아니어서 다음 저장이 원본을 사본 값으로 덮는다 — 구현은 이 상태를 남기지 않고 계약
    // 위반으로 끝낸다(platform::Fatal). 같은 handle·접근으로 Write가 성공했으므로 정상 경로에서는
    // 일어나지 않는다.
    virtual void Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle asset) noexcept = 0;
};

// 복제 hook이 원본 bulk를 읽고 사본에 쓸 bulk byte·대표 칸 값을 주는 곳이다(Docs/Design/
// LevelPackage/04-CookDuplicateReferences.ko.md 4.2절 — 레벨 복제가 본문을 다시 인코딩한다).
// EditorPackageSet 복제가 구현한다. hook 호출 동안만 유효하다. 원본 패키지는 바뀌지 않고, 메모리
// 객체는 쓰기 동안만 ReplaceFields 값을 지닌다. 제자리 문구 재발급(AssetTextReissueHook)도 같은
// sink를 쓴다 — 그때 "사본"은 다시 쓰는 같은 패키지다.
class AssetDuplicateSink {
public:
    // 원본 패키지(context.object의 패키지)의 bulk raw byte다. span은 sink가 살아 있는 동안
    // 유효하다. 오류: 빈 ref InvalidArgument, 없는 entry NotFound, 저장소 읽기 오류.
    virtual Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept = 0;

    // 사본에서 original 자리에 raw를 쓴다(raw는 소비된다 — writer가 원본 ref 대신 새 크기·해시의
    // ref를 쓴다). 같은 original을 두 번 바꾸면 InvalidArgument다. 오류: 빈 original
    // InvalidArgument, 할당 실패.
    virtual Result<void> ReplaceBulk(const BulkDataRef& original, Array<uint8>&& raw) noexcept = 0;

    // 사본 대표 에셋의 칸 값을 준다(fields를 쓰기가 끝날 때까지 맡는다 — AssetDuplicateFields).
    // 오류: null fields·두 번째 호출 InvalidArgument(fields는 버린다).
    virtual Result<void> ReplaceFields(UniquePtr<AssetDuplicateFields>&& fields) noexcept = 0;

    // 복제 결과 경고를 남긴다(EditorPackageSet 경고 DuplicateWarning — 복제는 계속된다). 오류:
    // 경고가 아닌 코드(AssetDiagnosticIsWarning) InvalidArgument, 할당 실패.
    virtual Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept = 0;

protected:
    ~AssetDuplicateSink() = default;
};

// 묶음 복제 기록이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G1). 형식은 기록 종류
// (Guid)를 정한 모듈이 이것을 상속해 정하고, 기록 hook이 만들어 묶음 문맥이 쥔다. 읽는 쪽은 같은
// 종류로 static_cast한다.
class ROCKS_ASSETRUNTIME_API AssetDuplicateRecord {
public:
    AssetDuplicateRecord() noexcept = default;
    AssetDuplicateRecord(const AssetDuplicateRecord&) = delete;
    AssetDuplicateRecord& operator=(const AssetDuplicateRecord&) = delete;
    virtual ~AssetDuplicateRecord() noexcept = default;
};

// hook에 넘기는 문맥이다(hook 호출 동안만 유효하다).
struct ROCKS_ASSETRUNTIME_API AssetTypeHookContext {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    ObjectHandle object;
    // 지금 부른 hook이 등록된 타입이다(CallBase가 그 위부터 찾는다).
    TypeId hookType;
    const AssetTypeHookTable& table;
    TypeRegistry& types;
    // 저장할 패키지 id다(복제면 사본 id — AssetSystem 7.1절 17 A2e3b). object는 원본
    // 객체이므로 태그·Build 의존이 패키지 정체성(id)을 써야 하면 객체의 값 대신 이것을 쓴다.
    AssetId asset{};
    // 묶음 복제 문맥이다(복제·기록 hook — Advanced Copy, Docs/Design/Prefab/31-GroupDuplicate.ko.md
    // 16.39.2절 G1). 평범한 복제와 다른 hook은 null이다(그때 복제 hook은 자기만 있는 묶음 — 원본 →
    // 사본 하나 — 처럼 동작한다).
    AssetDuplicateGroup* group = nullptr;

    // base 사슬에서 hookType 위의 가장 가까운 태그·Build hook을 부른다(없으면 아무것도 하지 않고
    // 성공). 오류: 그 hook의 오류, 타입 조회 오류.
    Result<void> CallBaseTags(AssetTagSink& sink) const noexcept;
    Result<void> CallBaseBuildDependencies(AssetDependencySink& sink) const noexcept;
    Result<void> CallBaseNormalizeSettings(Span<const StringView> assignedFields) const noexcept;
    Result<void> CallBaseRebuildSource(Span<const StringView> assignedFields,
                                       AssetSourceRebuildSink& sink) const noexcept;
};

using AssetTagHook = Result<void> (*)(const AssetTypeHookContext& context,
                                      AssetTagSink& sink) noexcept;
using AssetBuildDependencyHook = Result<void> (*)(const AssetTypeHookContext& context,
                                                  AssetDependencySink& sink) noexcept;
// 설정 정규화 hook이다(12.12절). context.object의 설정을 UE와 같은 규칙으로 고쳐 쓴다(쓰기는
// ObjectRegistry::ResolveForWrite). assignedFields는 이번 명령이 대입·되돌린 최상위 필드 이름이다
// (새 임포트·재임포트에서 대입이 없으면 빈다). 두 번 불러도 결과가 같아야 한다. 오류: 객체 접근
// 오류(실패하면 명령이 실패한다).
using AssetSettingsNormalizeHook = Result<void> (*)(const AssetTypeHookContext& context,
                                                    Span<const StringView> assignedFields) noexcept;
// 원본 재구성 hook이다(12.14절 A5j2 — UE UpdateSourceFromSourceTextures 대응). 다른 에셋을 원본으로
// 묶는 필드(assignedFields에 있을 때만)에서 context.object의 원본을 다시 만든다. 서비스가 정규화
// hook 앞에서 부른다(asset-set·asset-new·원소 재임포트 전파). EditorPackageSet::Open도 새로 연
// 패키지마다 부른다(까닭 Open — A5j2c). 두 번 불러도 결과가 같아야 한다.
// 오류: sink.Fail의 오류(진단), 객체 접근 오류, 할당 실패.
using AssetSourceRebuildHook = Result<void> (*)(const AssetTypeHookContext& context,
                                                Span<const StringView> assignedFields,
                                                AssetSourceRebuildSink& sink) noexcept;
// 복제 hook이다(LevelPackage 4.2절 — 에셋 Duplicate가 writer 복제 옵션으로 쓰기 직전에 부른다,
// ID 수정에는 부르지 않는다). context.object는 원본 대표 에셋, context.asset은 사본 id다. 사본에만
// 다른 bulk byte(값으로 담은 본문의 다시 매긴 Entity Guid 등)를 sink.ReplaceBulk로 준다. 같은
// 입력이면 같은 결과여야 한다(결정성). 오류: sink·객체 접근 오류(실패하면 복제가 실패한다).
using AssetDuplicateHook = Result<void> (*)(const AssetTypeHookContext& context,
                                            AssetDuplicateSink& sink) noexcept;
// 묶음 복제 기록 hook이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G1).
// context.object는 원본 대표 에셋, context.asset은 그 사본 id, context.group은 묶음이다. kind
// 기록(그 모듈이 정한 형식)을 만든다. 원본만 읽고 바꾸지 않는다. 같은 입력이면 같은 기록이어야
// 한다(결정성). 다른 원본의 기록이 필요하면 context.group->Record로 찾는다. 오류: 모르는 kind
// NotFound, 객체 접근·계산 오류.
using AssetDuplicateRecordHook = Result<UniquePtr<AssetDuplicateRecord>> (*)(
    const AssetTypeHookContext& context, Guid kind) noexcept;
// 제자리 문구 재발급 hook이다(Docs/Design/Localization 7.3절 "LZ5c3e2b1 구현 규칙" —
// text-fix-ids `--apply`, 에디터 집합의 ReissueTextIds가 writer reissueTextIds로 쓰기 직전에
// 부른다). context.object는 대표 에셋, context.asset은 그 패키지의 지금 id다(복제가 아니다).
// 값 그래프 본문(레벨·prefab)이 본문 bulk 안의 chosen(GuidLess 엄격 오름차순·null 없음,
// 하나 이상) 에셋 문구 id만 DeriveChosenTextId(context.asset, chosen, 옛 id)로 바꾼 byte를
// sink.ReplaceBulk로 준다(Entity·instance Guid·참조·다른 문구는 그대로). 대표 칸에 값으로 담은
// 문구(prefab override 등)는 sink.ReplaceFields로 준다. 바꿀 값이 없으면 주지 않는다. 메모리 객체
// 값은 바꾸지 않는다. 같은 입력이면 같은 결과여야 한다. 오류: sink·객체 접근·본문
// 인코딩 오류(실패하면 재발급이 실패하고 파일은 그대로다).
using AssetTextReissueHook = Result<void> (*)(const AssetTypeHookContext& context,
                                              Span<const Guid> chosen,
                                              AssetDuplicateSink& sink) noexcept;

// 타입 하나의 hook이다(모두 null일 수 있다 — null이면 그 종류는 base 사슬 위로 찾는다).
struct AssetTypeHooks {
    AssetTagHook tags = nullptr;
    AssetBuildDependencyHook buildDependencies = nullptr;
    AssetSettingsNormalizeHook normalizeSettings = nullptr;
    AssetSourceRebuildHook rebuildSource = nullptr;
    AssetDuplicateHook duplicate = nullptr;
    AssetDuplicateRecordHook duplicateRecord = nullptr;
    AssetTextReissueHook reissueTexts = nullptr;
    // 이 타입(과 파생)이 World 데이터를 값(graph 본문)으로 담는 대표 에셋인지다 — 레벨·prefab
    // (Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.3절). 그런 패키지의 export는
    // 대표 에셋뿐이라 객체 경로가 있는 Soft 참조는 풀리지 않으므로 저장이
    // WorldObjectSoftReference로 거부한다(경로가 빈 값 — 에셋 자체 — 은 정상이다).
    bool valueGraphRepresentative = false;
    // 타입별 확장이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절 — 레벨 복제가 배치 원소
    // 타입의 다시 매기기 hook을 찾는다). 형식은 extensionKind(그 형식의 이름 Guid — 읽는 모듈이
    // 정한다)가 정하고, 등록·조회는 그 모듈의 typed API로 감싼다. 확장 항목은 hook 칸·표지를 둘 수
    // 없다. 표의 열쇠는 (타입, extensionKind)다(hook 항목은 종류 0 — 같은 타입에 hook 항목 하나와
    // 종류마다 확장 항목 하나씩). extension은 등록보다 오래 산다.
    const void* extension = nullptr;
    Guid extensionKind{};
};

// 등록 handle이다. 소멸하거나 Release하면 표에서 그 항목을 지운다(모듈 등록 수명에 묶는다).
class ROCKS_ASSETRUNTIME_API AssetTypeHookRegistration {
public:
    AssetTypeHookRegistration() noexcept = default;
    AssetTypeHookRegistration(AssetTypeHookRegistration&& other) noexcept;
    AssetTypeHookRegistration& operator=(AssetTypeHookRegistration&& other) noexcept;
    AssetTypeHookRegistration(const AssetTypeHookRegistration&) = delete;
    AssetTypeHookRegistration& operator=(const AssetTypeHookRegistration&) = delete;
    ~AssetTypeHookRegistration();

    void Release() noexcept;

    bool IsActive() const noexcept {
        return table_ != nullptr;
    }

private:
    friend class AssetTypeHookTable;

    AssetTypeHookTable* table_ = nullptr;
    TypeId type{};
    Guid kind{};
};

class ROCKS_ASSETRUNTIME_API AssetTypeHookTable {
public:
    AssetTypeHookTable(Allocator& allocator, TypeRegistry& types) noexcept;
    // 모든 등록 handle을 놓은 뒤에 소멸해야 한다(남아 있으면 Fatal — 수명 계약 위반).
    ~AssetTypeHookTable();
    AssetTypeHookTable(const AssetTypeHookTable&) = delete;
    AssetTypeHookTable& operator=(const AssetTypeHookTable&) = delete;

    // type의 hook(또는 확장 — extension·extensionKind)을 등록한다. 오류: 0 type·모두 null이고
    // 표지도 확장도 없는 hooks InvalidArgument, 확장과 종류 중 하나만 있음·확장 항목에 hook 칸·표지
    // InvalidArgument, 같은 (type, 종류) AlreadyExists, 할당 실패. 표는 등록 handle보다 오래 살아야
    // 한다.
    Result<AssetTypeHookRegistration> Register(TypeId type, AssetTypeHooks hooks) noexcept;

    // (type, kind)로 등록한 확장이다(정확히 그 타입 — base 사슬을 보지 않는다). 없으면 null.
    // kind 0이면 null이다. 할당하지 않는다.
    //
    // 사용 예:
    //   const auto* hook = static_cast<const EntityRemapPlacementHook*>(
    //       table.FindExtension(elementType, LevelPlacementRemapExtension));
    const void* FindExtension(TypeId type, Guid kind) const noexcept;

    // type부터 base 사슬로 가장 가까운 확장이다. 하위 타입에도 쓰는 확장(레벨 노드 태그 등)이
    // 부른다. 없으면 null이다. 할당하지 않는다. 오류: 사슬의 타입 조회 오류(미등록 타입은 그
    // 오류).
    Result<const void*> FindNearestExtension(TypeId type, Guid kind) const noexcept;

    // kind로 등록한 확장을 등록한 차례로 out 끝에 더한다. 어느 타입에 등록했는지와 상관없이 그
    // 종류의 확장을 모두 볼 때 쓴다. kind 0이면 아무것도 더하지 않는다. 오류: 할당 실패(out은
    // 그대로다).
    //
    // 사용 예:
    //   Array<const void*> hooks(allocator);
    //   auto found = table.CollectExtensions(LevelRecordTagsExtension, hooks);
    Result<void> CollectExtensions(Guid kind, Array<const void*>& out) const noexcept;

    // object(대표 에셋 — 타입 type)의 태그·Build 의존을 sink에 모은다. type에서 base 사슬로 가장
    // 가까운 hook 하나를 부른다(없으면 아무것도 하지 않고 성공). 오류: hook의 오류, 타입 조회
    // 오류(미등록 타입은 그 오류).
    // asset은 저장할 패키지 id다(문맥의 asset — 복제면 사본 id).
    Result<void> CollectTags(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle object, TypeId type, AssetId asset,
                             AssetTagSink& sink) const noexcept;
    Result<void> CollectBuildDependencies(ObjectRegistry& registry,
                                          const ObjectAccessContext& access, ObjectHandle object,
                                          TypeId type, AssetId asset,
                                          AssetDependencySink& sink) const noexcept;
    // object의 설정을 정규화한다(가장 가까운 정규화 hook 하나 — 없으면 아무것도 하지 않고 성공).
    // 오류: hook의 오류, 타입 조회 오류.
    Result<void> NormalizeSettings(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle object, TypeId type, AssetId asset,
                                   Span<const StringView> assignedFields) const noexcept;
    // object의 원본을 다시 만든다(가장 가까운 원본 재구성 hook 하나 — 없으면 아무것도 하지 않고
    // 성공). 오류: hook의 오류, 타입 조회 오류.
    Result<void> RebuildSource(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle object, TypeId type, AssetId asset,
                               Span<const StringView> assignedFields,
                               AssetSourceRebuildSink& sink) const noexcept;

    // object(원본 대표 에셋 — 타입 type)의 복제 hook을 부른다(가장 가까운 hook 하나 — 없으면
    // 아무것도 하지 않고 성공). asset은 사본 id다. group은 묶음 복제 문맥이다(평범한 복제는 null).
    // 오류: hook의 오류, 타입 조회 오류.
    Result<void> PrepareDuplicate(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object, TypeId type, AssetId asset,
                                  AssetDuplicateSink& sink,
                                  AssetDuplicateGroup* group = nullptr) const noexcept;

    // object(원본 대표 에셋 — 타입 type)의 묶음 복제 기록 kind를 만든다(가장 가까운 기록 hook
    // 하나). asset은 사본 id다. 보통 AssetDuplicateGroup::Record가 부른다. 오류: 기록 hook이 없음
    // NotFound, hook의 오류, 타입 조회 오류.
    Result<UniquePtr<AssetDuplicateRecord>>
    MakeDuplicateRecord(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle object, TypeId type, AssetId asset, AssetDuplicateGroup& group,
                        Guid kind) const noexcept;

    // object(대표 에셋 — 타입 type)의 제자리 문구 재발급 hook을 부른다(가장 가까운 hook 하나).
    // hook이 없으면 리플렉션 그래프 타입은 아무것도 하지 않고 성공한다(그 Text는 writer
    // reissueTextIds가 바꾼다). 값 그래프 대표(valueGraphRepresentative)는 본문 bulk를 바꿀 곳이
    // 없으므로 Error 로그와 함께 Unsupported다. asset은 그 패키지의 지금 id, chosen은 고른 id
    // 목록이다(Localization 7.3절 LZ5c3e2b1). 인자는 호출 동안만 쓴다. 오류: chosen이 비었거나
    // 목록 꼴이 아님 InvalidArgument, hook 없는 값 그래프 대표 Unsupported, hook의 오류, 타입 조회
    // 오류.
    //
    // 사용 예(에디터 집합 — writer 전에):
    //   auto prepared = hooks.PrepareTextReissue(registry, access, representative, type, id,
    //                                            chosen, bulk);
    Result<void> PrepareTextReissue(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle object, TypeId type, AssetId asset,
                                    Span<const Guid> chosen,
                                    AssetDuplicateSink& sink) const noexcept;

    // type(또는 그 base 사슬)이 valueGraphRepresentative로 등록됐는지다. 오류: 사슬의 타입 조회
    // 오류(미등록 타입은 그 오류).
    Result<bool> IsValueGraphRepresentative(TypeId type) const noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

private:
    friend struct AssetTypeHookContext;
    friend class AssetTypeHookRegistration;

    struct Entry {
        TypeId type{};
        AssetTypeHooks hooks{};
    };

    // hook 종류다(Find가 찾는 칸).
    enum class HookKind : uint8 {
        Tags,
        BuildDependencies,
        NormalizeSettings,
        RebuildSource,
        ValueGraph,
        Duplicate,
        DuplicateRecord,
        TextReissue,
    };

    static bool HasHook(const AssetTypeHooks& hooks, HookKind kind) noexcept;

    // start부터(skipStart면 start의 base부터) base 사슬로 kind hook이 있는 가장 가까운 항목을
    // 찾는다(없으면 null). 오류: 사슬의 타입 조회 오류.
    Result<const Entry*> Find(TypeId start, HookKind kind, bool skipStart) const noexcept;
    void Remove(TypeId type, Guid kind) noexcept;

    TypeRegistry* types_;
    Array<Entry> entries_;
};

} // namespace rocks
