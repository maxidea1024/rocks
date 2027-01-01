#include "PackageInternal.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/BulkData.generated.h>
#include <AssetRuntime/DuplicatedTextId.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageClassDefaults.h>
#include <AssetRuntime/PackageHardDependencies.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetRuntime/PerPlatformResolver.h>
#include <Compression/CompressedBlocks.h>
#include <Compression/Compression.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Guid.h>
#include <Core/Hash/Crc32.h>
#include <AssetRuntime/PackageReader.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Serialization/RecordList.h>
#include <ContentHashing/ContentHasher.h>

namespace rocks {

namespace {

using namespace package_detail;

constexpr LogCategory LogPackageWriter{"PackageWriter"};
constexpr uint32 PackageWriterEditorOnlyFlag = static_cast<uint32>(FieldFlags::EditorOnly);
constexpr uint32 PackageWriterRequiredFlag = static_cast<uint32>(FieldFlags::Required);
// 복제가 쓰지 않는 필드 플래그다(A2e3b).
constexpr uint32 PackageWriterDuplicateFlags =
    static_cast<uint32>(FieldFlags::DuplicateTransient) |
    static_cast<uint32>(FieldFlags::NonTryoutDuplicateTransient);

ArchiveLimits SectionLimits() noexcept {
    ArchiveLimits limits;
    limits.maxTotalBytes = static_cast<usize>(PackageMaxSectionBytes);
    limits.maxValueBytes = static_cast<usize>(PackageMaxSectionBytes);
    limits.maxOperations = NumericLimits<uint64>::Max();
    limits.maxWork = NumericLimits<uint64>::Max();
    return limits;
}

template <class T>
Result<T> InvalidOption() noexcept {
    return Result<T>::Failure(ErrorCode::InvalidArgument);
}

// 저장 전 bulk ref 하나와 새 번호다(첫 출현 순 = 새 id 순).
struct BulkDraft {
    BulkDataRef original{};
    bool editorOnly = true;
};

// writer의 그래프 hook이다: 다른 패키지 객체는 import, weak 밖 대상은 null, Soft 참조 수집,
// BulkDataRef 재번호.
class WriterHooks final : public FieldCodecHooks {
public:
    // self는 쓰는 패키지 id(복제면 사본 id), source는 패키지의 지금 id다(복제가 아니면 self와
    // 같다 — 그 값을 가리키는 Soft 참조를 self로 바꾼다).
    WriterHooks(Allocator& allocator, ObjectRegistry& registry, const ObjectAccessContext& access,
                ObjectHandle package, AssetId self, AssetId source) noexcept
        : registry_(registry), access_(access), package_(package), self_(self), source_(source),
          softUses_(allocator), bulk_(allocator), bulkIds_(allocator), platform_(allocator) {
    }

    // 쿠킹 대상 프로파일이다(플랫폼별 값을 그 값으로 쓴다). 오류는 PerPlatformResolver::Begin과
    // 같다.
    Result<void> SetProfile(StringView profileId) noexcept {
        return platform_.Begin(registry_.Names(), profileId);
    }

    Result<AssetId> SubstituteSoftReference(const SoftReferenceInfo& info) noexcept override {
        return Result<AssetId>::Success(
            info.asset == source_ ? self_ : RemapPackageAssetId(remap_, info.asset));
    }

    // 복제 쓰기의 에셋 문구 재발급이다(Docs/Design/Localization 6.4절 "LZ5c2 구현 규칙"): 사본의
    // 번역이 원본과 엮이지 않게 사본 id에서 파생한 새 id를 준다(DeriveDuplicatedTextId — 같은 옛
    // id는 같은 새 id라 같은 에셋 안 복사본의 공유가 남고, 복제 hook이 바꾼 본문 Text와도 같은
    // 값이다, LevelPackage 4.2절 LZ5c2a2). 복제가 아닌 쓰기는 제자리 재발급 목록(Localization
    // 7.3절 LZ5c3e2b1)의 id만 자기 id에서 파생한 값으로 바꾸고, 목록이 없으면 그대로다.
    Result<Guid> SubstituteTextId(Guid id) noexcept override {
        if (reissueAllTextIds_) {
            return Result<Guid>::Success(DeriveDuplicatedTextId(self_, id));
        }

        if (chosenTextIds_.IsEmpty()) {
            return Result<Guid>::Success(id);
        }

        const Guid made = DeriveChosenTextId(self_, chosenTextIds_, id);
        reissuedTexts_ = reissuedTexts_ || !(made == id);
        return Result<Guid>::Success(made);
    }

    Result<void> CollectSoftReference(const SoftReferenceInfo& info) noexcept override {
        if (softCheck_ != nullptr) {
            AssetDiagnosticCode code = AssetDiagnosticCode::None;
            if (auto checked = softCheck_->Check(info, code); !checked) {
                rejectedSoft_ = code;
                rejectedSoftAsset_ = info.asset;
                return checked;
            }
        }

        if (info.asset == self_) {
            return Result<void>::Success();
        }

        DependencyUse use;
        use.asset = info.asset;
        use.hard = false;
        use.editorOnly = (info.effectiveFlags & PackageWriterEditorOnlyFlag) != 0;
        use.required = (info.effectiveFlags & PackageWriterRequiredFlag) != 0;
        return softUses_.TryPushBack(use);
    }

    Result<const void*> SubstituteStruct(const FieldCodecFrame& frame, TypeId type,
                                         const void* nativeKey, const void* in) noexcept override {
        (void)nativeKey;
        if (!(type == GeneratedType<BulkDataRef>::Id())) {
            return Result<const void*>::Success(platform_.Substitute(type, in));
        }

        const BulkDataRef& value = *static_cast<const BulkDataRef*>(in);
        if (value.IsEmpty()) {
            // 빈 값은 크기·해시도 0이어야 한다(로드가 손상으로 거부하는 값을 쓰지 않는다).
            if (IsMalformedEmptyBulkRef(value.rawBytes, value.hash)) {
                return Result<const void*>::Failure(ErrorCode::InvalidArgument);
            }

            return Result<const void*>::Success(in);
        }

        const bool editorOnly = (frame.effectiveFlags & PackageWriterEditorOnlyFlag) != 0;
        // 복제 대체(LevelPackage 4.2절): 원본 ref 자리를 대체 ref로 쓴다(번호 표는 원본 id로
        // 잇는다).
        const BulkDataRef* replaced = replacement_ != nullptr ? replacement_->Find(value) : nullptr;
        const BulkDataRef& used = replaced != nullptr ? *replaced : value;
        uint32 newId = 0;
        if (const uint32* known = bulkIds_.Find(value.bulkId)) {
            // 같은 옛 id는 같은 새 id다. 크기·해시가 다르면 메모리 상태가 모순이다.
            BulkDraft& draft = bulk_[*known - 1];
            if (!(draft.original == used)) {
                return Result<const void*>::Failure(ErrorCode::InvalidArgument);
            }

            draft.editorOnly = draft.editorOnly && editorOnly;
            newId = *known;
        } else {
            if (bulk_.Size() >= NumericLimits<uint32>::Max() - 1) {
                return Result<const void*>::Failure(ErrorCode::CapacityExceeded);
            }

            if (auto pushed = bulk_.TryPushBack(BulkDraft{used, editorOnly}); !pushed) {
                return Result<const void*>::Failure(pushed.Error());
            }

            newId = static_cast<uint32>(bulk_.Size());
            if (auto inserted = bulkIds_.Insert(value.bulkId, newId); !inserted) {
                return Result<const void*>::Failure(inserted.Error());
            }
        }

        substituted_ = used;
        substituted_.bulkId = newId;
        return Result<const void*>::Success(&substituted_);
    }

    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo& info) noexcept override {
        if (info.weak) {
            return Result<ExternalAdmission>::Success(ExternalAdmission::Null);
        }

        // 대상과 그 조상(outermost 포함)은 그래프 저장이 Exclude 정책에서 WriteUnsaveable로 생존·
        // 타입을 먼저 확인했다(같은 소유 스레드, 그 사이 Registry 변경 없음 — AS 5.7절 19). 그래서
        // 아래 조회 단언은 걸리지 않는다.
        auto outermost = registry_.GetOutermost(access_, info.target);
        ROCKS_ASSERT(outermost.IsOk());

        // 자기 패키지 객체는 import 대상이 아니다. 처리기가 뺀 부분 트리(PackageWriteOptions::
        // excludedObjects)의 대상만 null로 쓰고 센다(AssetSystem 10.6.1절 — 저장 불가 객체를 뺄
        // 때와 같은 규칙, 그래프 저장 진단 value 1).
        if (outermost.Value() == package_) {
            if (IsExcludedTarget(info.target)) {
                if (excludedReferences_ != NumericLimits<uint32>::Max()) {
                    ++excludedReferences_;
                }

                return Result<ExternalAdmission>::Success(ExternalAdmission::Null);
            }

            return Result<ExternalAdmission>::Success(ExternalAdmission::Reject);
        }

        auto type = registry_.AcquireType(access_, outermost.Value());
        ROCKS_ASSERT(type.IsOk());

        if (!type.Value().IsNativeA(NativeTypeKey<Package>())) {
            unpackaged_ = true;
            return Result<ExternalAdmission>::Success(ExternalAdmission::Reject);
        }

        // 다른 Package 객체 자체도 import 대상이 아니다(대상은 대표 에셋과 그 아래 객체 — AS 5.7절
        // 13).
        if (outermost.Value() == info.target) {
            return Result<ExternalAdmission>::Success(ExternalAdmission::Reject);
        }

        return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
    }

    void SetSoftCheck(PackageSoftReferenceCheck* check) noexcept {
        softCheck_ = check;
    }

    // 처리기가 뺀 객체 집합이다(PackageWriteOptions::excludedObjects — 쓰는 동안 산다, 비면 null).
    void SetExcludedObjects(const HashSet<ObjectHandle>* excluded) noexcept {
        excluded_ = excluded;
    }

    // 뺀 부분 트리의 대상이라 null로 쓴 강한 참조 수다(포화 — PackageWriteResult::
    // excludedReferences).
    uint32 ExcludedReferences() const noexcept {
        return excludedReferences_;
    }

    void SetBulkReplacement(const PackageBulkReplacement* replacement) noexcept {
        replacement_ = replacement;
    }

    // Soft 값의 참조 바꾸기 표다(A2k — 쓰는 동안 산다).
    void SetReferenceRemap(Span<const PackageAssetRemap> remap) noexcept {
        remap_ = remap;
    }

    // 에셋 문구 id를 새로 받는 쓰기인지다. all은 모든 id(복제·ID 수정 — duplicateId가 있는 쓰기),
    // chosen은 제자리 재발급 목록이다(복제가 아닌 쓰기 — 비면 바꾸지 않는다, 쓰는 동안 산다).
    void SetReissueTextIds(bool all, Span<const Guid> chosen) noexcept {
        reissueAllTextIds_ = all;
        chosenTextIds_ = chosen;
    }

    // 제자리 재발급 목록으로 에셋 문구 id를 하나라도 바꿨는지다(PackageWriteResult::reissuedTexts).
    bool ReissuedTexts() const noexcept {
        return reissuedTexts_;
    }

    // Soft 참조 검사가 거부한 진단 코드와 대상이다(거부가 없으면 None).
    AssetDiagnosticCode RejectedSoft() const noexcept {
        return rejectedSoft_;
    }

    AssetId RejectedSoftAsset() const noexcept {
        return rejectedSoftAsset_;
    }

    Span<const DependencyUse> SoftUses() const noexcept {
        return softUses_.View();
    }

    Span<const BulkDraft> Bulk() const noexcept {
        return bulk_.View();
    }

    bool SawUnpackaged() const noexcept {
        return unpackaged_;
    }

    // 쿠킹 쓰기가 거부한 이벤트 바인딩의 이유다(EventBindingNotCookable* — 없으면 0, ED24).
    int64 NotCookableEventBinding() const noexcept {
        return notCookableEventBinding_;
    }

    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (diagnostic.kind == FieldDiagnosticKind::EventBindingNotCookable) {
            notCookableEventBinding_ = diagnostic.value;
        }

        return Result<void>::Success();
    }

private:
    // target이나 그 조상(패키지 아래)이 뺀 객체인지다. target은 이 패키지 객체다(호출자가
    // outermost를 봤다).
    bool IsExcludedTarget(ObjectHandle target) const noexcept {
        if (excluded_ == nullptr) {
            return false;
        }

        for (ObjectHandle current = target; !(current == package_);) {
            if (excluded_->Contains(current)) {
                return true;
            }

            auto outer = registry_.GetOuter(access_, current);
            ROCKS_ASSERT(outer.IsOk());
            current = outer.Value();
        }

        return false;
    }

    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    ObjectHandle package_;
    AssetId self_;
    AssetId source_;
    const HashSet<ObjectHandle>* excluded_ = nullptr;
    uint32 excludedReferences_ = 0;
    Array<DependencyUse> softUses_;
    PackageSoftReferenceCheck* softCheck_ = nullptr;
    const PackageBulkReplacement* replacement_ = nullptr;
    Span<const PackageAssetRemap> remap_{};
    AssetDiagnosticCode rejectedSoft_ = AssetDiagnosticCode::None;
    AssetId rejectedSoftAsset_{};
    Array<BulkDraft> bulk_;
    // 옛 bulkId → 새 bulkId다(참조 수에 비례하게 — 같은 옛 id를 찾느라 bulk_를 훑지 않는다).
    HashMap<uint32, uint32> bulkIds_;
    // 플랫폼별 값을 푸는 부품이다(쿠킹 패키지만).
    PerPlatformResolver platform_;
    bool reissueAllTextIds_ = false;
    // 제자리 재발급 목록이다(PackageWriteOptions::reissueTextIds — 쓰는 동안 산다).
    Span<const Guid> chosenTextIds_{};
    bool reissuedTexts_ = false;
    BulkDataRef substituted_{};
    bool unpackaged_ = false;
    int64 notCookableEventBinding_ = 0;
};

// import 초안이다(외부 참조 대상 하나 또는 그 Outer 사슬의 한 단계 — 객체마다 하나).
struct ImportDraft {
    explicit ImportDraft(Allocator& allocator) noexcept : name(allocator) {
    }

    AssetId asset{};
    String name;
    TypeId type{};
    // Outer 사슬 위 초안 번호(1부터)다. 대표 에셋 바로 아래 객체와 대표 에셋 자신은 0이다(outer
    // import 0 — AS 5.2절).
    uint32 parent = 0;
    // 이 항목이 외부 참조 slot이면 그 번호(1부터), Outer 사슬로만 생긴 항목이면 0이다.
    uint32 slot = 0;
};

// 외부 참조 대상이 속한 패키지다(대표 에셋과 그 타입 — Hard 의존 expectedType).
struct ImportPackage {
    AssetId asset{};
    ObjectHandle representative{};
    TypeId type{};
};

// 패키지 handle의 AssetId다.
Result<AssetId> PackageIdOf(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle package) noexcept {
    auto borrow = registry.Resolve<Package>(access, package);
    if (!borrow) {
        return Result<AssetId>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    ROCKS_ASSERT(pointer.IsOk());

    return Result<AssetId>::Success(pointer.Value()->Id());
}

// import 초안 모음이다. 객체마다 초안 하나이고 Outer 사슬은 이미 있는 초안에서 멈추며 패키지
// 조회는 패키지마다 한 번이다 — 외부 참조 대상과 그 Outer 수에 비례한다(AS 5.7절 13).
class ImportBuilder {
public:
    // remap은 import 패키지 id 바꾸기 표다(A2k — 쓰는 동안 산다, 비면 바꾸지 않는다).
    ImportBuilder(Allocator& allocator, ObjectRegistry& registry, const ObjectAccessContext& access,
                  Span<const PackageAssetRemap> remap) noexcept
        : allocator_(allocator), registry_(registry), access_(access), remap_(remap),
          drafts_(allocator), byObject_(allocator), packages_(allocator), types_(allocator),
          chain_(allocator) {
    }

    // 외부 참조 slot(1부터)의 대상과 그 Outer 사슬(대표 에셋 아래)을 더한다. 대상과 그 조상은
    // 그래프 저장이 Exclude 정책에서 WriteUnsaveable로 생존·타입을 먼저 확인했으므로(같은 소유
    // 스레드, 그 사이 Registry 변경 없음) 이 함수와 PackageOf의 조회 단언은 걸리지 않는다(AS 5.7절
    // 19).
    //
    // 오류: 대상 패키지가 null id면 InvalidArgument, 대표 에셋이 없으면 NotFound, Registry 조회의
    // 오류와 할당 실패는 그대로다.
    Result<void> Add(const GraphExternal& external, uint32 slot) noexcept {
        auto outermost = registry_.GetOutermost(access_, external.target);
        ROCKS_ASSERT(outermost.IsOk());

        auto package = PackageOf(outermost.Value());
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        // 대상부터 위로 걷되 이미 초안이 있는 객체나 대표 에셋에서 멈춘다.
        chain_.Clear();
        uint32 attach = 0;
        for (ObjectHandle cursor = external.target;;) {
            if (const uint32* known = byObject_.Find(cursor)) {
                attach = *known;
                break;
            }

            if (auto pushed = chain_.TryPushBack(cursor); !pushed) {
                return pushed;
            }

            if (cursor == package.Value().representative) {
                break;
            }

            auto outer = registry_.GetOuter(access_, cursor);
            ROCKS_ASSERT(outer.IsOk());

            if (outer.Value() == package.Value().representative) {
                break;
            }

            // 대표 에셋이 있는 패키지는 이름 있는 자식을 가질 수 없으므로(정체성 규칙 8) 사슬은
            // 패키지에 닿기 전에 대표 에셋을 지난다.
            ROCKS_ASSERT(!(outer.Value() == outermost.Value()));

            cursor = outer.Value();
        }

        // 위에서부터 초안을 만든다(부모 번호가 먼저 정해진다).
        for (usize position = chain_.Size(); position > 0; --position) {
            const ObjectHandle object = chain_[position - 1];
            auto added = drafts_.TryEmplaceBack(allocator_);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            ImportDraft& draft = *added.Value();
            draft.asset = package.Value().asset;
            draft.parent = attach;
            if (auto name = registry_.GetName(access_, object, draft.name); !name) {
                return name;
            }

            if (object == external.target) {
                draft.type = external.type;
            } else {
                auto type = registry_.AcquireType(access_, object);
                ROCKS_ASSERT(type.IsOk());

                draft.type = type.Value().Id();
            }

            attach = static_cast<uint32>(drafts_.Size());
            if (auto inserted = byObject_.Insert(object, attach); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        drafts_[attach - 1].slot = slot;
        return Result<void>::Success();
    }

    Array<ImportDraft>& Drafts() noexcept {
        return drafts_;
    }

    // asset의 대표 에셋 타입이다. Hard 의존은 모두 Add를 거친 외부 참조에서 나오므로 그 패키지의
    // 타입이 언제나 있다(Add가 보지 않은 asset으로 부르는 것은 호출자 오류다).
    TypeId RepresentativeType(AssetId asset) const noexcept {
        const TypeId* type = types_.Find(asset.value);
        ROCKS_ASSERT(type != nullptr);
        return *type;
    }

    // ObjectImports 순서(AS 5.2절 — assetId 오름차순, 같은 에셋 안은 깊이 우선이고 같은 outer
    // 아래는 이름 byte 오름차순)의 초안 번호(0부터)를 order에 채운다. 자식 목록은 (asset, parent,
    // 이름) 정렬 한 번으로 만든다.
    Result<void> Order(Array<uint32>& order) noexcept {
        const usize count = drafts_.Size();
        Array<uint32> sorted(allocator_);
        Array<uint32> begin(allocator_);
        Array<uint32> end(allocator_);
        struct Frame {
            uint32 cursor = 0;
            uint32 end = 0;
        };

        Array<Frame> stack(allocator_);
        if (auto resized = sorted.TryResize(count); !resized) {
            return resized;
        }

        if (auto resized = begin.TryResize(count + 1); !resized) {
            return resized;
        }

        if (auto resized = end.TryResize(count + 1); !resized) {
            return resized;
        }

        if (auto reserved = order.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = stack.TryReserve(count); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < count; ++index) {
            sorted[index] = static_cast<uint32>(index);
        }

        const Array<ImportDraft>& drafts = drafts_;
        sorted.Sort([&drafts](uint32 left, uint32 right) noexcept {
            const ImportDraft& a = drafts[left];
            const ImportDraft& b = drafts[right];
            if (a.asset.value != b.asset.value) {
                return GuidLess(a.asset.value, b.asset.value);
            }

            if (a.parent != b.parent) {
                return a.parent < b.parent;
            }

            return BytesLess(a.name.View(), b.name.View());
        });
        for (usize position = 0; position < count; ++position) {
            const uint32 parent = drafts_[sorted[position]].parent;
            if (parent != 0) {
                if (end[parent] == 0) {
                    begin[parent] = static_cast<uint32>(position);
                }

                end[parent] = static_cast<uint32>(position + 1);
            }
        }

        // 에셋마다 parent 0 항목이 정렬 순서에서 먼저 온다. 각 뿌리에서 깊이 우선으로 내보낸다.
        for (usize position = 0; position < count; ++position) {
            const uint32 root = sorted[position];
            if (drafts_[root].parent != 0) {
                continue;
            }

            (void)order.TryPushBack(root);
            (void)stack.TryPushBack(Frame{begin[root + 1], end[root + 1]});
            while (!stack.IsEmpty()) {
                Frame& top = stack[stack.Size() - 1];
                if (top.cursor >= top.end) {
                    (void)stack.TryPopBack();
                    continue;
                }

                const uint32 child = sorted[top.cursor++];
                (void)order.TryPushBack(child);
                (void)stack.TryPushBack(Frame{begin[child + 1], end[child + 1]});
            }
        }

        return Result<void>::Success();
    }

private:
    Result<ImportPackage> PackageOf(ObjectHandle outermost) noexcept {
        if (const ImportPackage* known = packages_.Find(outermost)) {
            return Result<ImportPackage>::Success(*known);
        }

        auto asset = PackageIdOf(registry_, access_, outermost);
        ROCKS_ASSERT(asset.IsOk());

        if (asset.Value().IsNull()) {
            return Result<ImportPackage>::Failure(ErrorCode::InvalidArgument);
        }

        auto representative = registry_.FindObject(access_, outermost, StringView());
        if (!representative) {
            return Result<ImportPackage>::Failure(representative.Error());
        }

        auto type = registry_.AcquireType(access_, representative.Value());
        ROCKS_ASSERT(type.IsOk());

        // 함께 복사한 에셋을 가리키면 사본 id로 쓴다(A2k — 객체 경로는 그대로다).
        const ImportPackage package{RemapPackageAssetId(remap_, asset.Value()),
                                    representative.Value(), type.Value().Id()};
        // 바꾸기로 두 패키지가 한 id가 되면(to가 바꾸지 않은 다른 참조 대상의 id) 거부한다.
        if (!remap_.IsEmpty() && types_.Contains(package.asset.value)) {
            return Result<ImportPackage>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto inserted = packages_.Insert(outermost, package); !inserted) {
            return Result<ImportPackage>::Failure(inserted.Error());
        }

        if (auto inserted = types_.InsertOrAssign(package.asset.value, package.type); !inserted) {
            return Result<ImportPackage>::Failure(inserted.Error());
        }

        return Result<ImportPackage>::Success(package);
    }

    Allocator& allocator_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    Span<const PackageAssetRemap> remap_;
    Array<ImportDraft> drafts_;
    HashMap<ObjectHandle, uint32> byObject_;
    HashMap<ObjectHandle, ImportPackage> packages_;
    HashMap<Guid, TypeId> types_;
    Array<ObjectHandle> chain_;
};

Result<void> BuildVersionList(Allocator& allocator, Span<const Guid> ids,
                              Span<const uint32> versions, RecordBuilder& parent,
                              Guid field) noexcept {
    RecordListLimits listLimits;
    listLimits.maxItems = PackageMaxObjectImports;
    listLimits.maxPayloadBytes = static_cast<usize>(PackageMaxSectionBytes);
    RecordListBuilder list(allocator, listLimits);
    for (usize index = 0; index < ids.Size(); ++index) {
        RecordBuilder item(allocator, VersionItemSchema, 1);
        uint8 guid[16];
        StoreLittleEndian<uint64>(guid, ids[index].high);
        StoreLittleEndian<uint64>(guid + 8, ids[index].low);
        uint8 version[4];
        StoreLittleEndian<uint32>(version, versions[index]);
        if (auto added = item.AddField(VersionItemIdField, WireType::Guid, guid); !added) {
            return added;
        }

        if (auto added = item.AddField(VersionItemVersionField, WireType::U32, version); !added) {
            return added;
        }

        auto built = item.Build();
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        if (auto added = list.AddItem(built.Value().View()); !added) {
            return added;
        }
    }

    return list.Finish(parent, field);
}

// 클래스 기본값 목록(RecordList[{id, fingerprint}] — A5c)을 parent의 Summary 필드로 쓴다.
Result<void> BuildClassDefaultsList(Allocator& allocator, Span<const PackageClassDefaults> rows,
                                    RecordBuilder& parent) noexcept {
    RecordListLimits listLimits;
    listLimits.maxItems = PackageMaxExports;
    listLimits.maxPayloadBytes = static_cast<usize>(PackageMaxSectionBytes);
    RecordListBuilder list(allocator, listLimits);
    for (const PackageClassDefaults& row : rows) {
        RecordBuilder item(allocator, ClassDefaultsItemSchema, 1);
        uint8 guid[16];
        StoreLittleEndian<uint64>(guid, row.type.high);
        StoreLittleEndian<uint64>(guid + 8, row.type.low);
        if (auto added = item.AddField(ClassDefaultsItemIdField, WireType::Guid, guid); !added) {
            return added;
        }

        if (auto added =
                item.AddField(ClassDefaultsItemFingerprintField, WireType::Bytes,
                              Span<const uint8>(row.fingerprint.bytes, ContentHash::Bytes));
            !added) {
            return added;
        }

        auto built = item.Build();
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        if (auto added = list.AddItem(built.Value().View()); !added) {
            return added;
        }
    }

    return list.Finish(parent, SummaryClassDefaultsField);
}

Result<void> AddEngineVersion(Allocator& allocator, RecordBuilder& parent, Guid field,
                              EngineVersion version) noexcept {
    RecordBuilder record(allocator, EngineVersionSchema, 1);
    const Guid ids[3] = {EngineVersionMajorField, EngineVersionMinorField, EngineVersionPatchField};
    const uint32 values[3] = {version.majorVersion, version.minorVersion, version.patchVersion};
    for (usize index = 0; index < 3; ++index) {
        uint8 bytes[4];
        StoreLittleEndian<uint32>(bytes, values[index]);
        if (auto added = record.AddField(ids[index], WireType::U32, bytes); !added) {
            return added;
        }
    }

    auto built = record.Build();
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    return parent.AddField(field, WireType::Record, built.Value().View());
}

// 0 byte를 count개 붙인다.
Result<void> AppendZerosTo(PackageSink& sink, uint64 count) noexcept {
    static constexpr uint8 Zeros[512] = {};
    while (count > 0) {
        const uint64 chunk = count < sizeof(Zeros) ? count : sizeof(Zeros);
        if (auto appended = sink.Append(Span<const uint8>(Zeros, static_cast<usize>(chunk)));
            !appended) {
            return appended;
        }

        count -= chunk;
    }

    return Result<void>::Success();
}

// sink 위치를 추적하며 섹션을 쓰고 표 항목을 모은다.
class SectionWriter {
public:
    SectionWriter(PackageSink& sink, Allocator& allocator) noexcept
        : sink_(sink), sections_(allocator) {
    }

    Result<void> Begin() noexcept {
        position_ = 0;
        if (auto zeros = AppendZerosTo(sink_, PackageHeaderBytes); !zeros) {
            return zeros;
        }

        position_ = PackageHeaderBytes;
        return Result<void>::Success();
    }

    Result<void> Pad(uint64 alignment) noexcept {
        const uint64 aligned = AlignUp(position_, alignment);
        if (auto zeros = AppendZerosTo(sink_, aligned - position_); !zeros) {
            return zeros;
        }

        position_ = aligned;
        return Result<void>::Success();
    }

    Result<void> Append(Span<const uint8> bytes) noexcept {
        if (auto appended = sink_.Append(bytes); !appended) {
            return appended;
        }

        position_ += bytes.Size();
        return Result<void>::Success();
    }

    // 비-Bulk 섹션 하나를 8 정렬로 쓴다.
    Result<void> WriteSection(PackageSectionKind kind, Span<const uint8> bytes,
                              uint32 schemaVersion = PackageSectionSchemaVersion) noexcept {
        if (bytes.Size() > PackageMaxSectionBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto padded = Pad(PackageSectionAlignment); !padded) {
            return padded;
        }

        PackageSectionEntry entry;
        entry.kind = kind;
        entry.flags = PackageSectionRequiredFlags(kind);
        entry.offset = position_;
        entry.bytes = bytes.Size();
        entry.crc32 = Crc32(bytes);
        entry.schemaVersion = schemaVersion;
        if (auto pushed = sections_.TryPushBack(entry); !pushed) {
            return pushed;
        }

        return Append(bytes);
    }

    // 0 byte를 count개 붙인다(나중에 WriteAt으로 채울 자리).
    Result<void> AppendZeros(uint64 count) noexcept {
        if (auto zeros = AppendZerosTo(sink_, count); !zeros) {
            return zeros;
        }

        position_ += count;
        return Result<void>::Success();
    }

    // 이미 쓴 범위 [offset, offset + bytes.Size())를 덮어쓴다.
    Result<void> WriteAt(uint64 offset, Span<const uint8> bytes) noexcept {
        return sink_.WriteAt(offset, bytes);
    }

    // 직접 쓴 섹션(Bulk)의 표 항목을 더한다.
    Result<void> AddEntry(const PackageSectionEntry& entry) noexcept {
        return sections_.TryPushBack(entry);
    }

    uint64 Position() const noexcept {
        return position_;
    }

    Span<const PackageSectionEntry> Sections() const noexcept {
        return sections_.View();
    }

private:
    PackageSink& sink_;
    Array<PackageSectionEntry> sections_;
    uint64 position_ = 0;
};

// sidecar 파일 출력이다(AS 20.1 3·4). 쓰는 byte마다 파일 전체 SHA-256과 블록 SHA-256을 함께 잰다.
class SidecarWriter {
public:
    SidecarWriter(Allocator& allocator, PackageSink& sink) noexcept
        : sink_(sink), blocks_(allocator) {
    }

    Result<void> Append(Span<const uint8> bytes) noexcept {
        if (auto appended = sink_.Append(bytes); !appended) {
            return appended;
        }

        whole_.Update(bytes);
        usize offset = 0;
        while (offset < bytes.Size()) {
            const usize room = static_cast<usize>(SidecarHashBlockBytes - blockFill_);
            const usize take = bytes.Size() - offset < room ? bytes.Size() - offset : room;
            block_.Update(bytes.Slice(offset, take));
            blockFill_ += take;
            offset += take;
            if (blockFill_ == SidecarHashBlockBytes) {
                if (auto pushed = blocks_.TryPushBack(block_.Finish()); !pushed) {
                    return pushed;
                }

                blockFill_ = 0;
            }
        }

        position_ += bytes.Size();
        return Result<void>::Success();
    }

    Result<void> Pad(uint32 alignment) noexcept {
        static constexpr uint8 Zeros[512] = {};
        uint64 count = AlignUp(position_, alignment) - position_;
        while (count > 0) {
            const uint64 chunk = count < sizeof(Zeros) ? count : sizeof(Zeros);
            if (auto appended = Append(Span<const uint8>(Zeros, static_cast<usize>(chunk)));
                !appended) {
                return appended;
            }

            count -= chunk;
        }

        return Result<void>::Success();
    }

    // 마지막 짧은 블록을 닫고 Sidecar 섹션 byte를 만든다.
    Result<void> Finish(Array<uint8>& section, ContentHash& hash) noexcept {
        if (blockFill_ != 0) {
            if (auto pushed = blocks_.TryPushBack(block_.Finish()); !pushed) {
                return pushed;
            }

            blockFill_ = 0;
        }

        hash = whole_.Finish();
        const usize bytes = SidecarSectionFixedBytes + ContentHash::Bytes * blocks_.Size();
        if (auto sized = section.TryResize(bytes); !sized) {
            return sized;
        }

        uint8* out = section.Data();
        StoreLittleEndian<uint64>(out, position_);
        for (usize i = 0; i < ContentHash::Bytes; ++i) {
            out[8 + i] = hash.bytes[i];
        }

        StoreLittleEndian<uint32>(out + 40, SidecarHashBlockBytes);
        StoreLittleEndian<uint32>(out + 44, static_cast<uint32>(blocks_.Size()));
        for (usize block = 0; block < blocks_.Size(); ++block) {
            for (usize i = 0; i < ContentHash::Bytes; ++i) {
                out[SidecarSectionFixedBytes + ContentHash::Bytes * block + i] =
                    blocks_[block].bytes[i];
            }
        }

        return Result<void>::Success();
    }

    uint64 Position() const noexcept {
        return position_;
    }

private:
    PackageSink& sink_;
    ContentHasher whole_;
    ContentHasher block_;
    uint64 blockFill_ = 0;
    Array<ContentHash> blocks_;
    uint64 position_ = 0;
};

// sidecar 결과다(Sidecar 섹션 byte와 파일 크기·SHA-256).
struct SidecarOutcome {
    explicit SidecarOutcome(Allocator& allocator) noexcept : section(allocator) {
    }

    Array<uint8> section;
    uint64 fileBytes = 0;
    ContentHash hash{};
};

// 배치 표 값이다(0 = 패키지 안, 그 밖은 1 + SidecarKind).
constexpr uint8 PlacementOf(SidecarKind kind) noexcept {
    return static_cast<uint8>(1 + static_cast<uint8>(kind));
}

// 파일 종류 kind의 bulk를 그 sidecar 파일에 쓴다(머리 → entry 본문을 bulkAlignment 정렬로 BulkIndex
// 순서대로 — AS 20.1 3·21.1 2). raw를 그대로(codec None) 쓰고 index[position]에 파일 안 위치를
// 채운다.
Result<void> WriteSidecar(Allocator& allocator, PackageSink* sink, SidecarKind kind,
                          const PackageWriteOptions& options, uint32 alignment,
                          Span<const BulkDraft> drafts, Span<const uint8> placements,
                          Array<PackageBulkEntry>& index, AssetId self, SidecarOutcome& outcome,
                          AssetDiagnostic* failure) noexcept {
    const uint8 placement = PlacementOf(kind);
    uint32 count = 0;
    uint64 fileBytes = SidecarHeaderBytes;
    for (usize position = 0; position < drafts.Size(); ++position) {
        if (placements[position] == placement) {
            ++count;
            fileBytes = AlignUp(fileBytes, alignment) + drafts[position].original.rawBytes;
        }
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    uint8 header[SidecarHeaderBytes] = {};
    const uint8* magic = kind == SidecarKind::Optional ? OptionalSidecarMagic : SidecarMagic;
    for (usize i = 0; i < 4; ++i) {
        header[i] = magic[i];
    }

    StoreLittleEndian<uint16>(header + 4, SidecarFormatVersion);
    StoreLittleEndian<uint16>(header + 6, static_cast<uint16>(SidecarHeaderBytes));
    StoreLittleEndian<uint32>(header + 8, alignment);
    StoreLittleEndian<uint32>(header + 12, count);
    StoreLittleEndian<uint64>(header + 16, fileBytes);
    StoreLittleEndian<uint64>(header + 24, self.value.high);
    StoreLittleEndian<uint64>(header + 32, self.value.low);
    StoreLittleEndian<uint32>(header + 60, Crc32(Span<const uint8>(header, 60)));
    SidecarWriter out(allocator, *sink);
    if (auto written = out.Append(Span<const uint8>(header, SidecarHeaderBytes)); !written) {
        return written;
    }

    Array<uint8> scratch(allocator);
    for (usize position = 0; position < drafts.Size(); ++position) {
        if (placements[position] != placement) {
            continue;
        }

        const BulkDraft& draft = drafts[position];
        auto raw = options.bulkSource->ReadTransientBulk(draft.original, scratch);
        if (!raw) {
            return Result<void>::Failure(raw.Error());
        }

        if (raw.Value().Size() != draft.original.rawBytes ||
            !(ContentHasher::Hash(raw.Value()) == draft.original.hash)) {
            return FailAsset<void>(
                failure, AssetDiagnosticCode::CorruptPackage, ErrorCode::CorruptData, self,
                static_cast<uint32>(SidecarSectionKind(kind)), draft.original.bulkId);
        }

        if (auto padded = out.Pad(alignment); !padded) {
            return padded;
        }

        PackageBulkEntry& entry = index[position];
        entry.bulkId = static_cast<uint32>(position + 1);
        entry.flags = static_cast<uint32>(SidecarEntryFlag(kind));
        entry.offset = out.Position();
        entry.rawBytes = raw.Value().Size();
        entry.storedBytes = raw.Value().Size();
        entry.hash = draft.original.hash;
        entry.codec = BulkCodec::None;
        entry.crc32 = Crc32(raw.Value());
        if (auto appended = out.Append(raw.Value()); !appended) {
            return appended;
        }
    }

    // 미리 센 파일 크기와 실제로 쓴 크기는 같다(같은 rawBytes·정렬).
    ROCKS_ASSERT(out.Position() == fileBytes);
    outcome.fileBytes = fileBytes;
    return out.Finish(outcome.section, outcome.hash);
}

// bulk entry를 Bulk 섹션에 쓰고 BulkIndex 항목을 모은다. Zstd는 entry마다 블록 컨테이너(RCBK —
// PackageBulkBlockSizeLog2 블록)로 블록 하나씩 압축해 sink에 흘려 쓰고, 인덱스 자리는 비워 뒀다가
// 끝에 WriteAt으로 채운다 — 압축 메모리는 블록 하나다(AS 5.5절 3, 5.7절 6). 저장 CRC는 인덱스와
// payload의 CRC를 이어 붙여(Crc32Combine) 만든다.
Result<void> WriteBulk(Allocator& allocator, SectionWriter& out, const PackageWriteOptions& options,
                       uint32 alignment, Span<const BulkDraft> drafts,
                       Array<PackageBulkEntry>& index, AssetId self, SidecarOutcome& sidecar,
                       SidecarOutcome& optionalSidecar, AssetDiagnostic* failure) noexcept {
    if (drafts.IsEmpty()) {
        return Result<void>::Success();
    }

    if (options.bulkSource == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 배치(AS 20.1 1·21.1 1): Sidecar·Optional은 쿠킹 패키지에 그 출력이 있을 때만 받는다.
    Array<uint8> placements(allocator);
    if (auto sized = placements.TryResize(drafts.Size()); !sized) {
        return sized;
    }

    usize packaged = 0;
    for (usize position = 0; position < drafts.Size(); ++position) {
        const PackageBulkPlacement wanted =
            options.bulkSource->Placement(drafts[position].original);
        const bool outside = wanted != PackageBulkPlacement::Package;
        const SidecarKind kind = wanted == PackageBulkPlacement::Optional ? SidecarKind::Optional
                                                                          : SidecarKind::Streaming;
        PackageSink* sink =
            kind == SidecarKind::Optional ? options.optionalSidecar : options.sidecar;
        if (outside && (options.kind != PackageKind::Cooked || sink == nullptr ||
                        drafts[position].editorOnly)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // rawBytes 0인 bulk는 읽을 byte가 없으므로 패키지 안에 둔다(AS 20.1 4).
        const bool placedOutside = outside && drafts[position].original.rawBytes != 0;
        placements[position] = placedOutside ? PlacementOf(kind) : 0;
        packaged += placedOutside ? 0 : 1;
    }

    // BulkIndex는 bulkId(= 위치 + 1) 순서다 — 세 공간에 나눠 써도 자리에 채운다.
    if (auto sized = index.TryResize(drafts.Size()); !sized) {
        return sized;
    }

    if (auto streamed =
            WriteSidecar(allocator, options.sidecar, SidecarKind::Streaming, options, alignment,
                         drafts, placements.View(), index, self, sidecar, failure);
        !streamed) {
        return streamed;
    }

    if (auto optional = WriteSidecar(allocator, options.optionalSidecar, SidecarKind::Optional,
                                     options, alignment, drafts, placements.View(), index, self,
                                     optionalSidecar, failure);
        !optional) {
        return optional;
    }

    if (packaged == 0) {
        return Result<void>::Success();
    }

    if (auto padded = out.Pad(alignment); !padded) {
        return padded;
    }

    const uint64 start = out.Position();
    bool first = true;
    Result<CompressedBlocksSettings> blocks =
        Result<CompressedBlocksSettings>::Failure(ErrorCode::None);
    if (options.bulkCodec == BulkCodec::Zstd) {
        // 기본 Zstd 설정은 상수이고 블록 크기는 범위 안이라 실패하지 않는다.
        auto settings = CompressionSettings::TryDefault(CompressionFormat::Zstd);
        ROCKS_ASSERT(settings.IsOk());
        blocks = CompressedBlocksSettings::TryMake(settings.Value(), PackageBulkBlockSizeLog2);
        ROCKS_ASSERT(blocks.IsOk());
    }

    Array<uint8> payload(allocator);
    Array<uint8> container(allocator);
    // bulk를 하나씩만 메모리에 둔다(7.1절 28).
    Array<uint8> scratch(allocator);
    for (usize position = 0; position < drafts.Size(); ++position) {
        if (placements[position] != 0) {
            continue;
        }

        const BulkDraft& draft = drafts[position];
        // 저장 byte 재사용(12.12절): 같은 codec의 이전 파일 entry는 다시 압축하지 않고 복사한다.
        // 0 byte entry는 늘 None이라 쓰기 codec이 Zstd면 여기 오지 않는다(codec이 다르다).
        auto stored = options.bulkSource->ReadStoredBulk(draft.original);
        if (!stored && stored.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(stored.Error());
        }

        const BulkCodec wanted = draft.original.rawBytes == 0 ? BulkCodec::None : options.bulkCodec;
        bool reuse = stored && stored.Value().codec == wanted &&
                     stored.Value().rawBytes == draft.original.rawBytes &&
                     stored.Value().hash == draft.original.hash;
        if (reuse && Crc32(stored.Value().stored) != stored.Value().crc32) {
            // 저장 byte의 CRC가 틀리면(캐시된 reader가 제자리에서 다시 쓴 파일을 본다 등)
            // 재사용하지 않고 아래 원본 경로로 읽는다 — 그 경로는 hash로 검증하므로 결과가 캐시
            // 상태에 기대지 않는다.
            Log::Warning(LogPackageWriter,
                         "Stored bytes of bulk {BulkId} failed their CRC check; re-encoding from "
                         "the raw payload instead of reusing them",
                         draft.original.bulkId);
            reuse = false;
        }

        if (reuse) {
            const PackageStoredBulk& copy = stored.Value();
            if (!first) {
                if (auto padded = out.Pad(alignment); !padded) {
                    return padded;
                }
            }

            first = false;
            PackageBulkEntry entry;
            entry.bulkId = static_cast<uint32>(position + 1);
            entry.flags = draft.editorOnly ? static_cast<uint32>(BulkEntryFlags::EditorOnly) : 0;
            entry.offset = out.Position() - start;
            entry.rawBytes = copy.rawBytes;
            entry.hash = copy.hash;
            entry.storedBytes = copy.stored.Size();
            entry.codec = copy.codec;
            entry.crc32 = copy.crc32;
            if (auto appended = out.Append(copy.stored); !appended) {
                return appended;
            }

            index[position] = entry;
            continue;
        }

        auto raw = options.bulkSource->ReadTransientBulk(draft.original, scratch);
        if (!raw) {
            return Result<void>::Failure(raw.Error());
        }

        if (raw.Value().Size() != draft.original.rawBytes ||
            !(ContentHasher::Hash(raw.Value()) == draft.original.hash)) {
            return FailAsset<void>(
                failure, AssetDiagnosticCode::CorruptPackage, ErrorCode::CorruptData, self,
                static_cast<uint32>(PackageSectionKind::Bulk), draft.original.bulkId);
        }

        if (!first) {
            if (auto padded = out.Pad(alignment); !padded) {
                return padded;
            }
        }

        first = false;
        const Span<const uint8> bytes = raw.Value();
        PackageBulkEntry entry;
        entry.bulkId = static_cast<uint32>(position + 1);
        // 쿠킹은 EditorOnly 필드를 쓰지 않으므로(치환 hook이 불리지 않는다) EditorOnly 초안이 없다.
        entry.flags = draft.editorOnly ? static_cast<uint32>(BulkEntryFlags::EditorOnly) : 0;
        entry.offset = out.Position() - start;
        entry.rawBytes = bytes.Size();
        entry.hash = draft.original.hash;
        // 0 byte entry는 압축할 것이 없어 언제나 None이다.
        if (options.bulkCodec == BulkCodec::Zstd && !bytes.IsEmpty()) {
            auto writer = CompressedBlocksWriter::TryBegin(blocks.Value(), bytes.Size(), allocator);
            if (!writer) {
                return Result<void>::Failure(writer.Error());
            }

            const usize indexBytes = writer.Value().IndexBytes();
            const uint64 entryStart = out.Position();
            if (auto reserved = out.AppendZeros(indexBytes); !reserved) {
                return reserved;
            }

            constexpr usize blockBytes = usize{1} << PackageBulkBlockSizeLog2;
            uint32 payloadCrc = 0;
            uint64 payloadBytes = 0;
            for (usize offset = 0; offset < bytes.Size(); offset += blockBytes) {
                const usize length =
                    bytes.Size() - offset < blockBytes ? bytes.Size() - offset : blockBytes;
                payload.Clear();
                if (auto appended =
                        writer.Value().TryAppendBlock(bytes.Slice(offset, length), payload);
                    !appended) {
                    return Result<void>::Failure(appended.Error());
                }

                payloadCrc = Crc32(payload.View(), payloadCrc);
                payloadBytes += payload.Size();
                if (auto written = out.Append(payload.View()); !written) {
                    return written;
                }
            }

            if (auto resized = container.TryResize(indexBytes); !resized) {
                return resized;
            }

            // 모든 블록을 넣었고 container는 정확히 IndexBytes다(TryFinishIndex의 실패 조건이
            // 없다).
            auto finished = writer.Value().TryFinishIndex(container.View());
            ROCKS_ASSERT(finished.IsOk());

            if (auto patched = out.WriteAt(entryStart, container.View()); !patched) {
                return patched;
            }

            entry.storedBytes = indexBytes + payloadBytes;
            entry.codec = BulkCodec::Zstd;
            entry.crc32 = Crc32Combine(Crc32(container.View()), payloadCrc, payloadBytes);
        } else {
            entry.storedBytes = bytes.Size();
            entry.codec = BulkCodec::None;
            entry.crc32 = Crc32(bytes);
            if (auto appended = out.Append(bytes); !appended) {
                return appended;
            }
        }

        index[position] = entry;
    }

    PackageSectionEntry section;
    section.kind = PackageSectionKind::Bulk;
    section.flags = PackageSectionRequiredFlags(PackageSectionKind::Bulk);
    section.offset = start;
    section.bytes = out.Position() - start;
    section.crc32 = 0;
    return out.AddEntry(section);
}

Result<void> ValidateOptions(Allocator& scratch, const PackageWriteOptions& options,
                             uint32& alignment) noexcept {
    const bool editor = options.kind == PackageKind::Editor;
    if (options.kind != PackageKind::Editor && options.kind != PackageKind::Cooked) {
        return InvalidOption<void>();
    }

    alignment = options.bulkAlignment != 0
                    ? options.bulkAlignment
                    : (editor ? PackageEditorBulkAlignment : PackageDefaultCookedBulkAlignment);
    if (!IsPowerOfTwo(alignment) || alignment < PackageMinBulkAlignment ||
        alignment > PackageMaxBulkAlignment ||
        (options.bulkCodec != BulkCodec::None && options.bulkCodec != BulkCodec::Zstd)) {
        return InvalidOption<void>();
    }

    if (editor) {
        // 뺄 객체는 쿠킹 쓰기에만 준다(AssetSystem 10.6.1절).
        if (options.engineVersion.IsEmpty() || options.profileId.ByteCount() != 0 ||
            !options.excludedObjects.IsEmpty()) {
            return InvalidOption<void>();
        }
    } else if (options.profileId.ByteCount() == 0 ||
               options.profileId.ByteCount() > PackageMaxStringBytes ||
               !options.profileId.IsValidUtf8() || !options.importRecord.IsEmpty() ||
               !options.tags.IsEmpty() || !options.extraDependencies.IsEmpty() ||
               !options.duplicateId.IsNull()) {
        return InvalidOption<void>();
    }

    // bulk 대체 테이블은 복제 쓰기와 제자리 문구 재발급 쓰기에만 쓴다(LevelPackage 4.2절,
    // Localization 7.3절 LZ5c3e2b1c — 값 그래프 본문을 hook이 바꾼다).
    if (options.bulkReplacement != nullptr && options.duplicateId.IsNull() &&
        options.reissueTextIds.IsEmpty()) {
        return InvalidOption<void>();
    }

    // 참조 바꾸기 표도 복제 쓰기에만 쓴다(A2k — 쿠킹은 duplicateId가 이미 거부됐다). from 오름차순·
    // 중복·null·제자리를 거부한다(지금 id·사본 id와의 관계는 쓰기에서 본다).
    if (!options.referenceRemap.IsEmpty() && options.duplicateId.IsNull()) {
        return InvalidOption<void>();
    }

    // 제자리 재발급 목록은 복제가 아닌 에디터 쓰기에만 목록 꼴로 준다(Localization 7.3절
    // LZ5c3e2b1 — 복제는 모든 id를 바꾼다).
    if (!options.reissueTextIds.IsEmpty() &&
        (!options.duplicateId.IsNull() || !editor || !IsChosenTextIdList(options.reissueTextIds))) {
        return InvalidOption<void>();
    }

    for (usize index = 0; index < options.referenceRemap.Size(); ++index) {
        const PackageAssetRemap& entry = options.referenceRemap[index];
        if (entry.from.IsNull() || entry.to.IsNull() || entry.from == entry.to) {
            return InvalidOption<void>();
        }

        if (index != 0 &&
            !GuidLess(options.referenceRemap[index - 1].from.value, entry.from.value)) {
            return InvalidOption<void>();
        }

        // to는 표의 어느 from도 아니다(바뀐 id가 다른 패키지의 지금 id와 겹치지 않게).
        if (!(RemapPackageAssetId(options.referenceRemap, entry.to) == entry.to)) {
            return InvalidOption<void>();
        }
    }

    // to끼리 겹치지 않는다(두 패키지가 한 id로 합쳐지지 않게).
    if (options.referenceRemap.Size() > 1) {
        Array<Guid> targets(scratch);
        if (auto reserved = targets.TryReserve(options.referenceRemap.Size()); !reserved) {
            return reserved;
        }

        for (const PackageAssetRemap& entry : options.referenceRemap) {
            (void)targets.TryPushBack(entry.to.value);
        }

        targets.Sort(
            [](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });
        for (usize index = 1; index < targets.Size(); ++index) {
            if (targets[index - 1] == targets[index]) {
                return InvalidOption<void>();
            }
        }
    }

    for (usize index = 1; index < options.customVersions.Size(); ++index) {
        if (!GuidLess(options.customVersions[index - 1].id, options.customVersions[index].id)) {
            return InvalidOption<void>();
        }
    }

    for (const PackageDependencyEntry& extra : options.extraDependencies) {
        if (extra.asset.IsNull() || extra.expectedType != TypeId{} || extra.resident ||
            (extra.kind != PackageDependencyKind::Build &&
             extra.kind != PackageDependencyKind::ImportOwner)) {
            return InvalidOption<void>();
        }
    }

    if (editor && !options.residentDependencies.IsEmpty()) {
        return InvalidOption<void>();
    }

    for (usize index = 0; index < options.residentDependencies.Size(); ++index) {
        const PackageDependencyEntry& resident = options.residentDependencies[index];
        if (resident.asset.IsNull() || resident.kind != PackageDependencyKind::Hard ||
            resident.expectedType == TypeId{} || resident.required ||
            (index != 0 && !GuidLess(options.residentDependencies[index - 1].asset.value,
                                     resident.asset.value))) {
            return InvalidOption<void>();
        }
    }

    if (!options.importRecord.IsEmpty() && !ReadRecordHeader(options.importRecord)) {
        return InvalidOption<void>();
    }

    // Tags는 reader와 같은 규칙(키 엄격 오름차순)으로 검사한다 — 로드가 거부할 byte를 쓰지 않는다.
    if (!options.tags.IsEmpty()) {
        if (auto valid = ValidateTagsRecord(scratch, options.tags); !valid) {
            return valid.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(ErrorCode::OutOfMemory)
                       : InvalidOption<void>();
        }
    }

    return Result<void>::Success();
}

// PackageWriteOptions::excludedObjects를 검사하고 조회 집합으로 만든다(AssetSystem 10.6.1절). 이
// 패키지 아래 객체(대표 에셋과 패키지 자신 제외)만 받는다. 중복과 겹친 부분 트리는 받는다. 죽은
// handle·패키지 밖·대표 에셋은 InvalidArgument, 접근 오류(WrongThread·WrongContext)는 그대로다.
// 선언 subobject는 그것을 품은 객체도 목록에 있을 때만 받는다. 혼자 빼면 읽을 때 소유 객체가
// 기본값으로 다시 만들므로 InvalidArgument다(AS 5.8절).
Result<void> BuildExcludedSet(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle package, Span<const ObjectHandle> objects,
                              HashSet<ObjectHandle>& out) noexcept {
    for (ObjectHandle object : objects) {
        auto outer = registry.GetOuter(access, object);
        if (!outer) {
            const ErrorCode error = outer.Error();
            if (error == ErrorCode::WrongThread || error == ErrorCode::WrongContext) {
                return Result<void>::Failure(error);
            }

            return InvalidOption<void>();
        }

        // 패키지 바로 아래 객체는 대표 에셋이다(정체성 규칙 8 — ObjectFoundations 1.5절).
        if (object == package || outer.Value() == package) {
            return InvalidOption<void>();
        }

        auto outermost = registry.GetOutermost(access, object);
        if (!outermost || !(outermost.Value() == package)) {
            return InvalidOption<void>();
        }

        if (auto added = out.Add(object); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // 목록의 순서와 상관없게 모두 넣은 뒤에 본다.
    for (ObjectHandle object : objects) {
        auto origin = registry.GetOrigin(access, object);
        if (!origin) {
            return InvalidOption<void>();
        }

        ObjectHandle above = object;
        bool owned = origin.Value() != ObjectOrigin::ClassSubobject;
        while (!owned) {
            auto outer = registry.GetOuter(access, above);
            if (!outer || outer.Value() == package) {
                return InvalidOption<void>();
            }

            above = outer.Value();
            owned = out.Contains(above);
        }
    }

    return Result<void>::Success();
}

// export 집합이다(AS 5.1절 1단계 — WritePackage와 CollectPackageHardDependencies가 같은 계산을
// 쓴다, AssetSystem 10.6.3절).
struct ExportSet {
    explicit ExportSet(Allocator& allocator) noexcept
        : exports(allocator), entries(allocator), names(allocator), typeVersions(allocator) {
    }

    Array<ObjectHandle> exports;
    // export마다 항목이다(name은 비어 있다 — 호출자가 names로 채운다).
    Array<PackageExportEntry> entries;
    Array<String> names;
    // export마다 (타입, 스키마 버전)이다(정렬·중복 제거 전).
    Array<PackageTypeVersion> typeVersions;
};

// CollectInners(DepthFirst)에서 저장 불가 객체(unsaveableMask)·뺀 객체(excluded)와 그 부분 트리를
// 뺀 export 집합을 만든다. export 1은 대표 에셋(패키지 바로 아래 빈 이름 Asset)이어야 하고,
// 아니거나 비면 InvalidArgument다.
Result<void> CollectExportSet(Allocator& allocator, ObjectRegistry& registry,
                              const ObjectAccessContext& access, ObjectHandle package,
                              uint32 unsaveableMask, const HashSet<ObjectHandle>& excluded,
                              ExportSet& out) noexcept {
    Array<ObjectHandle> inners(allocator);
    if (auto collected = registry.CollectInners(access, package, InnerOrder::DepthFirst, inners);
        !collected) {
        return collected;
    }

    struct Frame {
        ObjectHandle handle{};
        uint32 exportIndex = 0;
        bool excluded = false;
    };

    Array<Frame> path(allocator);
    if (auto reserved = path.TryReserve(inners.Size() + 1); !reserved) {
        return reserved;
    }

    (void)path.TryPushBack(Frame{package, 0, false});
    for (ObjectHandle inner : inners) {
        auto outer = registry.GetOuter(access, inner);
        ROCKS_ASSERT(outer.IsOk());

        // DepthFirst 순서라 outer는 언제나 경로 위에 있다(맨 아래는 패키지).
        while (!(path[path.Size() - 1].handle == outer.Value())) {
            (void)path.TryPopBack();
            ROCKS_ASSERT(!path.IsEmpty());
        }

        const Frame parent = path[path.Size() - 1];
        auto type = registry.AcquireType(access, inner);
        ROCKS_ASSERT(type.IsOk());

        // 저장 불가 클래스·Runtime 출처 객체와 그 부분 트리를 뺀다(Docs/Design/Prefab 14.4절).
        // 처리기가 뺀 객체도 같은 자리에서 뺀다(AssetSystem 10.6.1절).
        bool skipped = parent.excluded || excluded.Contains(inner);
        if (!skipped) {
            auto unsaveable =
                IsUnsaveableObject(registry, access, inner, type.Value(), unsaveableMask);
            if (!unsaveable) {
                return Result<void>::Failure(unsaveable.Error());
            }

            skipped = unsaveable.Value();
        }

        Frame frame{inner, 0, skipped};
        if (!skipped) {
            if (out.exports.Size() >= PackageMaxExports) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            auto name = out.names.TryEmplaceBack(allocator);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (auto got = registry.GetName(access, inner, *name.Value()); !got) {
                return got;
            }

            // 첫 export의 부모는 언제나 패키지다: 저장되는 부모는 DepthFirst에서 자식보다 먼저
            // export되고, 제외된 부모의 자식은 함께 제외된다.
            const bool primary = out.exports.IsEmpty();
            ROCKS_ASSERT(!primary || parent.exportIndex == 0);
            if (primary && (name.Value()->ByteCount() != 0 ||
                            !type.Value().IsNativeA(NativeTypeKey<Asset>()))) {
                // export 1은 패키지 바로 아래 빈 이름 Asset(대표 에셋)이어야 한다.
                return InvalidOption<void>();
            }

            // 다른 export는 대표 에셋 아래다: 대표 자식이 있는 Outer(패키지)는 이름 있는 자식을
            // 가질 수 없다(정체성 규칙 8 — ObjectFoundations 1.5절). reader도 outer 0인 하위
            // export를 거부한다.
            ROCKS_ASSERT(primary || parent.exportIndex != 0);

            if (auto pushed = out.exports.TryPushBack(inner); !pushed) {
                return pushed;
            }

            PackageExportEntry entry;
            entry.type = type.Value().Id();
            entry.outerIndex = parent.exportIndex;
            entry.flags = primary ? static_cast<uint32>(PackageExportFlags::Primary) : 0;
            if (auto pushed = out.entries.TryPushBack(entry); !pushed) {
                return pushed;
            }

            frame.exportIndex = static_cast<uint32>(out.exports.Size());
            // 타입 표는 export마다 모은 뒤 정렬·중복 제거한다(export 수 × 타입 수로 찾지 않는다).
            if (auto pushed = out.typeVersions.TryPushBack(
                    PackageTypeVersion{entry.type, type.Value().Schema().version});
                !pushed) {
                return pushed;
            }
        }

        (void)path.TryPushBack(frame);
    }

    if (out.exports.IsEmpty()) {
        return InvalidOption<void>();
    }

    return Result<void>::Success();
}

// 쓰기의 그래프 저장 옵션이다(WritePackage와 CollectPackageHardDependencies 공통 — 미리 보기는
// referencesOnly로 바꾼다).
ObjectGraphSaveOptions MakePackageSaveOptions(PackageKind kind, uint32 unsaveableMask,
                                              bool duplicate, FieldCodecHooks& hooks) noexcept {
    ObjectGraphSaveOptions save;
    save.unsaveable = UnsaveablePolicy::Exclude;
    save.unsaveableTypeFlags = unsaveableMask;
    save.policy.rejectMissingRequired = true;
    save.policy.excludedFlags = (kind == PackageKind::Cooked ? PackageWriterEditorOnlyFlag : 0) |
                                (duplicate ? PackageWriterDuplicateFlags : 0);
    save.hooks = &hooks;
    save.externals = GraphExternalPolicy::Admit;
    save.writeNodeTable = false;
    return save;
}

// 쓰기의 저장 불가 클래스 mask다(쿠킹은 EditorOnly 클래스도 저장 불가다, A4e2b).
uint32 PackageUnsaveableMask(PackageKind kind) noexcept {
    return UnsaveableTypeFlags |
           (kind == PackageKind::Cooked ? static_cast<uint32>(TypeFlags::EditorOnly) : 0u);
}

} // namespace

Result<void> FilePackageSink::Append(Span<const uint8> bytes) noexcept {
    if (bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto written = file_.WriteAll(bytes.Data(), bytes.Size()); !written.status) {
        return Result<void>::Failure(FileErrorCode(written.status));
    }

    written_ += bytes.Size();
    return Result<void>::Success();
}

Result<void> FilePackageSink::WriteAt(uint64 offset, Span<const uint8> bytes) noexcept {
    if (offset > written_ || bytes.Size() > written_ - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint64 position = 0;
    if (auto sought =
            file_.Seek(static_cast<int64>(offset), platform::FileSeekOrigin::Begin, position);
        !sought) {
        return Result<void>::Failure(FileErrorCode(sought));
    }

    if (!bytes.IsEmpty()) {
        if (auto written = file_.WriteAll(bytes.Data(), bytes.Size()); !written.status) {
            return Result<void>::Failure(FileErrorCode(written.status));
        }
    }

    if (auto sought =
            file_.Seek(static_cast<int64>(written_), platform::FileSeekOrigin::Begin, position);
        !sought) {
        return Result<void>::Failure(FileErrorCode(sought));
    }

    return Result<void>::Success();
}

Result<void> MemoryPackageSink::Append(Span<const uint8> bytes) noexcept {
    return bytes_.TryAppend(bytes);
}

Result<void> MemoryPackageSink::WriteAt(uint64 offset, Span<const uint8> bytes) noexcept {
    if (offset > bytes_.Size() || bytes.Size() > bytes_.Size() - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < bytes.Size(); ++index) {
        bytes_[static_cast<usize>(offset) + index] = bytes[index];
    }

    return Result<void>::Success();
}

namespace package_detail {

Result<void> MergeDependencyUses(Allocator& scratch, Span<const DependencyUse> uses, AssetId self,
                                 Array<PackageDependencyEntry>& out) noexcept {
    // 에셋별 집계다.
    struct Tally {
        AssetId asset{};
        bool hard = false;
        bool hardRequired = false;
        bool hardEditor = false;
        bool hardEditorRequired = false;
        bool soft = false;
        bool softRequired = false;
        bool softEditor = false;
        bool softEditorRequired = false;
    };

    Array<DependencyUse> sorted(scratch);
    if (auto copied = sorted.TryAppend(uses); !copied) {
        return copied;
    }

    // 항목마다 그 종류를 정한 쓰임이 적어도 하나 있으므로 항목 수는 쓰임 수 이하다. 미리 잡아
    // 아래 추가는 할당하지 않는다.
    if (auto reserved = out.TryReserve(out.Size() + sorted.Size()); !reserved) {
        return reserved;
    }

    sorted.Sort([](const DependencyUse& left, const DependencyUse& right) noexcept {
        return GuidLess(left.asset.value, right.asset.value);
    });
    for (usize begin = 0; begin < sorted.Size();) {
        Tally tally;
        tally.asset = sorted[begin].asset;
        usize end = begin;
        for (; end < sorted.Size() && sorted[end].asset == tally.asset; ++end) {
            const DependencyUse& use = sorted[end];
            if (use.hard) {
                (use.editorOnly ? tally.hardEditor : tally.hard) = true;
                (use.editorOnly ? tally.hardEditorRequired : tally.hardRequired) |= use.required;
            } else {
                (use.editorOnly ? tally.softEditor : tally.soft) = true;
                (use.editorOnly ? tally.softEditorRequired : tally.softRequired) |= use.required;
            }
        }

        begin = end;
        if (tally.asset == self || tally.asset.IsNull()) {
            continue;
        }

        // 계열마다 종류를 정한다. EditorOnly 계열 둘은 한 항목으로 합친다.
        bool editorEntry = false;
        bool editorRequired = false;
        if (tally.hard) {
            (void)out.TryPushBack(PackageDependencyEntry{tally.asset, PackageDependencyKind::Hard,
                                                         TypeId{}, tally.hardRequired});
        } else if (tally.hardEditor) {
            editorEntry = true;
            editorRequired = tally.hardEditorRequired;
        }

        if (tally.soft) {
            (void)out.TryPushBack(PackageDependencyEntry{tally.asset, PackageDependencyKind::Soft,
                                                         TypeId{}, tally.softRequired});
        } else if (tally.softEditor) {
            editorEntry = true;
            editorRequired = editorRequired || tally.softEditorRequired;
        }

        if (editorEntry) {
            (void)out.TryPushBack(PackageDependencyEntry{
                tally.asset, PackageDependencyKind::EditorOnly, TypeId{}, editorRequired});
        }
    }

    return Result<void>::Success();
}

bool CoversDecodedWithStaleDefaults(Span<const PackageDependencyEntry> stored,
                                    Span<const PackageDependencyEntry> decoded, bool readOnly,
                                    usize& at) noexcept {
    using Kind = PackageDependencyKind;
    usize hard = 0;
    at = 0;
    for (const PackageDependencyEntry& want : decoded) {
        hard += want.kind == Kind::Hard ? 1 : 0;
        while (at < stored.Size() && GuidLess(stored[at].asset.value, want.asset.value)) {
            ++at;
        }

        bool found = false;
        for (usize scan = at; !found && scan < stored.Size() && stored[scan].asset == want.asset;
             ++scan) {
            const PackageDependencyEntry& have = stored[scan];
            if (have.resident) {
                continue;
            }

            if (have.kind == want.kind) {
                const bool sameRequired = want.kind == Kind::Hard ? have.required == want.required
                                                                  : have.required || !want.required;
                found = readOnly || sameRequired;
            } else {
                found = want.kind == Kind::EditorOnly && have.kind == Kind::Soft;
            }
        }

        if (!found) {
            return false;
        }
    }

    if (readOnly) {
        return true;
    }

    // 디코딩한 Hard는 위에서 모두 찾았고 두 목록에 같은 (에셋, 종류)가 둘 있지 않으므로 수가 같으면
    // 같다.
    for (at = 0; at < stored.Size(); ++at) {
        if (stored[at].kind == Kind::Hard && !stored[at].resident) {
            if (hard == 0) {
                return false;
            }

            --hard;
        }
    }

    return true;
}

} // namespace package_detail

Result<PackageWriteResult> WritePackage(Allocator& allocator, ObjectRegistry& registry,
                                        const ObjectAccessContext& access, ObjectHandle package,
                                        const PackageWriteOptions& options, PackageSink& sink,
                                        AssetDiagnostic* failure) noexcept {
    using Out = PackageWriteResult;
    // 에디터 데이터 없는 빌드는 에디터 패키지를 쓰지 않는다: 컴파일에서 빠진 EditorOnly 값을 잃는다
    // (Docs/Design/BuildTargets 3.4절 BD26·BS2c). 쿠킹 패키지는 EditorOnly 필드를 빼므로 쓸 수
    // 있다.
    if (options.kind == PackageKind::Editor && !ROCKS_WITH_EDITOR_DATA) {
        return Result<Out>::Failure(ErrorCode::Unsupported);
    }

    uint32 alignment = 0;
    if (auto valid = ValidateOptions(allocator, options, alignment); !valid) {
        return Result<Out>::Failure(valid.Error());
    }

    auto self = PackageIdOf(registry, access, package);
    if (!self) {
        return Result<Out>::Failure(self.Error());
    }

    if (self.Value().IsNull() || options.duplicateId == self.Value()) {
        return InvalidOption<Out>();
    }

    // 바꾸기 표(A2k): 지금 id 항목은 사본 id로만 갈 수 있고(여러 사본이 같은 표를 쓴다 — 자기
    // 참조는 duplicateId가 바꾼다), 다른 항목은 사본 id로 갈 수 없다(사본이 자기를 import한다).
    for (const PackageAssetRemap& entry : options.referenceRemap) {
        if ((entry.from == self.Value()) != (entry.to == options.duplicateId) ||
            entry.to == self.Value()) {
            return InvalidOption<Out>();
        }
    }

    // 쓰는 id(복제면 사본 id)와 패키지의 지금 id다.
    const AssetId sourceId = self.Value();
    const AssetId selfId = options.duplicateId.IsNull() ? sourceId : options.duplicateId;

    // 처리기가 뺀 객체다(AssetSystem 10.6.1절 — 쿠킹 쓰기만, 에디터 쓰기는 ValidateOptions가
    // 거부했다).
    HashSet<ObjectHandle> excluded(allocator);
    if (auto built = BuildExcludedSet(registry, access, package, options.excludedObjects, excluded);
        !built) {
        return Result<Out>::Failure(built.Error());
    }

    // 1. export 집합(깊이 우선, 저장 불가·뺀 부분 트리 제외 — 쿠킹은 EditorOnly 클래스도 저장
    // 불가다, A4e2b).
    const uint32 unsaveableMask = PackageUnsaveableMask(options.kind);
    ExportSet exportSet(allocator);
    if (auto collected = CollectExportSet(allocator, registry, access, package, unsaveableMask,
                                          excluded, exportSet);
        !collected) {
        return Result<Out>::Failure(collected.Error());
    }

    Array<ObjectHandle>& exports = exportSet.exports;
    Array<PackageExportEntry>& exportEntries = exportSet.entries;
    Array<String>& names = exportSet.names;
    Array<PackageTypeVersion>& typeVersions = exportSet.typeVersions;

    for (usize index = 0; index < exportEntries.Size(); ++index) {
        exportEntries[index].name = names[index].View();
    }

    typeVersions.Sort([](const PackageTypeVersion& left, const PackageTypeVersion& right) noexcept {
        return GuidLess(left.type, right.type);
    });
    usize uniqueTypes = 0;
    for (usize index = 0; index < typeVersions.Size(); ++index) {
        if (uniqueTypes == 0 || !(typeVersions[uniqueTypes - 1].type == typeVersions[index].type)) {
            typeVersions[uniqueTypes++] = typeVersions[index];
        }
    }

    (void)typeVersions.TryResize(uniqueTypes);

    // 2. Objects(graph v2).
    WriterHooks hooks(allocator, registry, access, package, selfId, sourceId);
    hooks.SetSoftCheck(options.softReferenceCheck);
    hooks.SetExcludedObjects(excluded.IsEmpty() ? nullptr : &excluded);
    hooks.SetBulkReplacement(options.bulkReplacement);
    hooks.SetReferenceRemap(options.referenceRemap);
    hooks.SetReissueTextIds(!options.duplicateId.IsNull(), options.reissueTextIds);
    // 에디터 패키지는 profileId가 비어 아무것도 바꾸지 않는다.
    if (auto named = hooks.SetProfile(options.profileId); !named) {
        return Result<Out>::Failure(named.Error());
    }
    ObjectGraphSaveOptions save =
        MakePackageSaveOptions(options.kind, unsaveableMask, !options.duplicateId.IsNull(), hooks);
    // 패키지는 차이 형식이다(A5b — 기준 레코드와 같은 값은 쓰지 않는다, 쿠킹은 집합 없이).
    save.baseline =
        options.kind == PackageKind::Cooked ? GraphBaseline::Cooked : GraphBaseline::Editor;
    save.overrides = options.kind == PackageKind::Cooked ? nullptr : options.overrides;
    Array<Guid> declaredSubobjects(allocator);
    save.declaredSubobjects = &declaredSubobjects;
    auto saved = SaveObjectGraphSet(allocator, registry, access, exports.View(), save);
    if (!saved) {
        if (hooks.RejectedSoft() != AssetDiagnosticCode::None) {
            auto failed = FailAsset<Out>(failure, hooks.RejectedSoft(), saved.Error(), selfId,
                                         static_cast<uint32>(PackageSectionKind::Objects), 0);
            if (failure != nullptr) {
                failure->related = hooks.RejectedSoftAsset();
            }

            return failed;
        }

        if (hooks.SawUnpackaged()) {
            return FailAsset<Out>(failure, AssetDiagnosticCode::UnpackagedReference, saved.Error(),
                                  selfId, static_cast<uint32>(PackageSectionKind::Objects), 0);
        }

        if (const int64 reason = hooks.NotCookableEventBinding(); reason != 0) {
            return FailAsset<Out>(
                failure, AssetDiagnosticCode::EventBindingNotCookable, saved.Error(), selfId,
                static_cast<uint32>(PackageSectionKind::Objects), static_cast<uint64>(reason));
        }

        return Result<Out>::Failure(saved.Error());
    }

    // 선언 subobject 항목이다(AS 5.8절). 하나라도 있으면 Exports 섹션의 버전이 올라간다.
    uint32 exportsVersion = PackageSectionSchemaVersion;
    ROCKS_ASSERT(declaredSubobjects.Size() == exportEntries.Size());
    for (usize index = 0; index < exportEntries.Size(); ++index) {
        if (declaredSubobjects[index] != Guid{}) {
            exportEntries[index].flags |=
                static_cast<uint32>(PackageExportFlags::DeclaredSubobject);
            exportEntries[index].subobjectId = declaredSubobjects[index];
            exportsVersion = PackageExportsSubobjectSchemaVersion;
        }
    }

    // 클래스 기본값 목록(A5c — RuntimeClassMetadata 'A5c 지문 연결'): 레코드 있는 export 클래스의
    // 지문이다(차이 저장이 이미 만들었으므로 조회). 레코드 없는 타입은 행이 없고, 레코드 실패는
    // 차이 저장이 먼저 실패한다(여기 오면 같은 실패를 돌려준다). typeVersions는 export 타입 정렬
    // 목록이다.
    Array<PackageClassDefaults> classDefaults(allocator);
    if (auto reserved = classDefaults.TryReserve(typeVersions.Size()); !reserved) {
        return Result<Out>::Failure(reserved.Error());
    }

    const ClassDefaultsConfiguration defaultsConfiguration =
        options.kind == PackageKind::Cooked ? ClassDefaultsConfiguration::Cooked
                                            : ClassDefaultsConfiguration::Editor;
    for (const PackageTypeVersion& row : typeVersions) {
        auto lease = registry.Types().Acquire(row.type);
        if (!lease) {
            return Result<Out>::Failure(lease.Error());
        }

        auto status = ResolvePackageClassDefaults(registry.Types(), lease.Value(),
                                                  defaultsConfiguration, allocator);
        if (!status) {
            return Result<Out>::Failure(status.Error());
        }

        switch (status.Value().availability) {
        case ClassDefaultsAvailability::Present:
            (void)classDefaults.TryPushBack(
                PackageClassDefaults{row.type, status.Value().fingerprint});
            break;
        case ClassDefaultsAvailability::WithoutRecord:
            break;
        case ClassDefaultsAvailability::Failed:
            return Result<Out>::Failure(status.Value().diagnostic.error != ErrorCode::None
                                            ? status.Value().diagnostic.error
                                            : ErrorCode::InvalidArgument);
        }
    }

    // 3. ObjectImports(AS 5.2절 순서 — 외부 참조 대상과 그 Outer 사슬, 객체마다 한 항목).
    const Span<const GraphExternal> externals = saved.Value().Externals();
    ImportBuilder importBuilder(allocator, registry, access, options.referenceRemap);
    for (usize slot = 0; slot < externals.Size(); ++slot) {
        if (auto added = importBuilder.Add(externals[slot], static_cast<uint32>(slot + 1));
            !added) {
            return Result<Out>::Failure(added.Error());
        }
    }

    const Array<ImportDraft>& drafts = importBuilder.Drafts();
    if (drafts.Size() > PackageMaxObjectImports) {
        return Result<Out>::Failure(ErrorCode::CapacityExceeded);
    }

    // order: import 번호 − 1 → 초안 번호, importOf: 초안 번호 → import 번호(1부터).
    Array<uint32> order(allocator);
    Array<uint32> importOf(allocator);
    Array<uint32> indexBySlot(allocator);
    if (auto ordered = importBuilder.Order(order); !ordered) {
        return Result<Out>::Failure(ordered.Error());
    }

    if (auto resized = importOf.TryResize(drafts.Size()); !resized) {
        return Result<Out>::Failure(resized.Error());
    }

    if (auto resized = indexBySlot.TryResize(externals.Size()); !resized) {
        return Result<Out>::Failure(resized.Error());
    }

    for (usize position = 0; position < order.Size(); ++position) {
        importOf[order[position]] = static_cast<uint32>(position + 1);
    }

    for (usize index = 0; index < drafts.Size(); ++index) {
        if (drafts[index].slot != 0) {
            indexBySlot[drafts[index].slot - 1] = importOf[index];
        }
    }

    if (auto assigned = saved.Value().AssignExternalIndices(indexBySlot.View(),
                                                            static_cast<uint32>(drafts.Size()));
        !assigned) {
        return Result<Out>::Failure(assigned.Error());
    }

    // 4. Dependencies.
    Array<DependencyUse> uses(allocator);
    if (auto reserved = uses.TryReserve(externals.Size() + hooks.SoftUses().Size()); !reserved) {
        return Result<Out>::Failure(reserved.Error());
    }

    for (usize slot = 0; slot < externals.Size(); ++slot) {
        DependencyUse use;
        use.asset = drafts[order[indexBySlot[slot] - 1]].asset;
        use.hard = true;
        use.editorOnly = (externals[slot].commonFlags & PackageWriterEditorOnlyFlag) != 0;
        use.required = externals[slot].required;
        (void)uses.TryPushBack(use);
    }

    (void)uses.TryAppend(hooks.SoftUses());

    Array<PackageDependencyEntry> dependencies(allocator);
    if (auto merged = MergeDependencyUses(allocator, uses.View(), selfId, dependencies); !merged) {
        return Result<Out>::Failure(merged.Error());
    }

    for (PackageDependencyEntry& entry : dependencies) {
        if (entry.kind == PackageDependencyKind::Hard) {
            entry.expectedType = importBuilder.RepresentativeType(entry.asset);
        }
    }

    if (auto reserved =
            dependencies.TryReserve(dependencies.Size() + options.extraDependencies.Size() +
                                    options.residentDependencies.Size());
        !reserved) {
        return Result<Out>::Failure(reserved.Error());
    }

    // 값이 이미 Hard로 가리키는 것은 그 항목이 그대로 맡는다. 둘 다 에셋 순이라 함께 훑는다.
    const usize valueDependencies = dependencies.Size();
    usize seen = 0;
    for (const PackageDependencyEntry& resident : options.residentDependencies) {
        if (resident.asset == selfId) {
            return InvalidOption<Out>();
        }

        while (seen < valueDependencies &&
               GuidLess(dependencies[seen].asset.value, resident.asset.value)) {
            ++seen;
        }

        bool known = false;
        for (usize at = seen; at < valueDependencies && dependencies[at].asset == resident.asset;
             ++at) {
            known = known || dependencies[at].kind == PackageDependencyKind::Hard;
        }

        if (!known) {
            PackageDependencyEntry added = resident;
            added.resident = true;
            (void)dependencies.TryPushBack(added);
        }
    }

    for (const PackageDependencyEntry& extra : options.extraDependencies) {
        if (extra.asset == selfId) {
            return InvalidOption<Out>();
        }

        (void)dependencies.TryPushBack(extra);
    }

    dependencies.Sort(DependencyLess);
    for (usize index = 1; index < dependencies.Size(); ++index) {
        if (!DependencyLess(dependencies[index - 1], dependencies[index])) {
            return InvalidOption<Out>();
        }
    }

    // 5. 섹션 byte.
    ArchiveWriter exportsBytes(allocator, SectionLimits());
    Result<void> written = exportsBytes.WriteU32(static_cast<uint32>(exportEntries.Size()));
    for (const PackageExportEntry& entry : exportEntries) {
        if (written) {
            written = exportsBytes.WriteString(entry.name);
        }

        if (written) {
            written = exportsBytes.WriteGuid(entry.type);
        }

        if (written) {
            written = exportsBytes.WriteU32(entry.outerIndex);
        }

        if (written) {
            written = exportsBytes.WriteU32(entry.flags);
        }

        if (written && entry.subobjectId != Guid{}) {
            written = exportsBytes.WriteGuid(entry.subobjectId);
        }
    }

    ArchiveWriter importsBytes(allocator, SectionLimits());
    if (written && !drafts.IsEmpty()) {
        written = importsBytes.WriteU32(static_cast<uint32>(drafts.Size()));
        for (usize position = 0; written && position < order.Size(); ++position) {
            const ImportDraft& draft = drafts[order[position]];
            written = importsBytes.WriteGuid(draft.asset.value);
            if (written) {
                written = importsBytes.WriteU32(draft.parent == 0 ? 0 : importOf[draft.parent - 1]);
            }

            if (written) {
                written = importsBytes.WriteString(draft.name.View());
            }

            if (written) {
                written = importsBytes.WriteGuid(draft.type);
            }
        }
    }

    ArchiveWriter dependencyBytes(allocator, SectionLimits());
    if (written && !dependencies.IsEmpty()) {
        written = dependencyBytes.WriteU32(static_cast<uint32>(dependencies.Size()));
        for (usize index = 0; written && index < dependencies.Size(); ++index) {
            const PackageDependencyEntry& entry = dependencies[index];
            written = dependencyBytes.WriteGuid(entry.asset.value);
            if (written) {
                written = dependencyBytes.WriteU32(static_cast<uint32>(entry.kind));
            }

            if (written) {
                written = dependencyBytes.WriteGuid(entry.expectedType);
            }

            if (written) {
                written = dependencyBytes.WriteU32((entry.required ? DependencyRequiredFlag : 0) |
                                                   (entry.resident ? DependencyResidentFlag : 0));
            }
        }
    }

    if (!written) {
        return Result<Out>::Failure(written.Error());
    }

    RecordLimits summaryLimits;
    summaryLimits.archive = SectionLimits();
    RecordBuilder summary(allocator, SummarySchema, SummarySchemaVersion, summaryLimits);
    {
        Array<Guid> ids(allocator);
        Array<uint32> versions(allocator);
        const usize rows = typeVersions.Size() > options.customVersions.Size()
                               ? typeVersions.Size()
                               : options.customVersions.Size();
        if (auto reserved = ids.TryReserve(rows); !reserved) {
            return Result<Out>::Failure(reserved.Error());
        }

        if (auto reserved = versions.TryReserve(rows); !reserved) {
            return Result<Out>::Failure(reserved.Error());
        }

        for (const PackageTypeVersion& row : typeVersions) {
            (void)ids.TryPushBack(row.type);
            (void)versions.TryPushBack(row.version);
        }

        if (auto list = BuildVersionList(allocator, ids.View(), versions.View(), summary,
                                         SummaryTypesField);
            !list) {
            return Result<Out>::Failure(list.Error());
        }

        ids.Clear();
        versions.Clear();
        for (const PackageCustomVersion& row : options.customVersions) {
            (void)ids.TryPushBack(row.id);
            (void)versions.TryPushBack(row.version);
        }

        if (auto list = BuildVersionList(allocator, ids.View(), versions.View(), summary,
                                         SummaryCustomVersionsField);
            !list) {
            return Result<Out>::Failure(list.Error());
        }

        if (auto list = BuildClassDefaultsList(allocator, classDefaults.View(), summary); !list) {
            return Result<Out>::Failure(list.Error());
        }
    }

    if (options.kind == PackageKind::Editor) {
        if (auto added =
                AddEngineVersion(allocator, summary, SummarySavedByField, options.engineVersion);
            !added) {
            return Result<Out>::Failure(added.Error());
        }

        if (auto added = AddEngineVersion(allocator, summary, SummaryCompatibleWithField,
                                          options.engineVersion.CompatibleBaseline());
            !added) {
            return Result<Out>::Failure(added.Error());
        }
    } else {
        uint8 cooker[4];
        StoreLittleEndian<uint32>(cooker, options.cookerVersion);
        const Span<const uint8> profile(reinterpret_cast<const uint8*>(options.profileId.Data()),
                                        options.profileId.ByteCount());
        Result<void> added = summary.AddField(SummaryProfileIdField, WireType::String, profile);
        if (added) {
            added = summary.AddField(
                SummaryProfileSettingsField, WireType::Bytes,
                Span<const uint8>(options.profileSettings.bytes, ContentHash::Bytes));
        }

        if (added) {
            added = summary.AddField(SummaryCookerVersionField, WireType::U32, cooker);
        }

        if (!added) {
            return Result<Out>::Failure(added.Error());
        }
    }

    auto summaryBytes = summary.Build();
    if (!summaryBytes) {
        return Result<Out>::Failure(summaryBytes.Error());
    }

    Array<uint8> objects = saved.Value().TakeBytes();

    // 6. 물리 배치: 헤더 자리 → 섹션(kind 순) → 섹션 표 → 헤더.
    SectionWriter out(sink, allocator);
    Result<void> step = out.Begin();
    if (step) {
        step = out.WriteSection(PackageSectionKind::Summary, summaryBytes.Value().View());
    }

    if (step) {
        step = out.WriteSection(PackageSectionKind::Exports, exportsBytes.View(), exportsVersion);
    }

    if (step && !drafts.IsEmpty()) {
        step = out.WriteSection(PackageSectionKind::ObjectImports, importsBytes.View());
    }

    if (step && !dependencies.IsEmpty()) {
        step = out.WriteSection(PackageSectionKind::Dependencies, dependencyBytes.View());
    }

    if (step) {
        step = out.WriteSection(PackageSectionKind::Objects, objects.View());
    }

    if (step && !options.importRecord.IsEmpty()) {
        step = out.WriteSection(PackageSectionKind::ImportRecord, options.importRecord);
    }

    if (step && !options.tags.IsEmpty()) {
        step = out.WriteSection(PackageSectionKind::Tags, options.tags);
    }

    Array<PackageBulkEntry> bulkIndex(allocator);
    SidecarOutcome sidecar(allocator);
    SidecarOutcome optionalSidecar(allocator);
    if (step) {
        step = WriteBulk(allocator, out, options, alignment, hooks.Bulk(), bulkIndex, selfId,
                         sidecar, optionalSidecar, failure);
    }

    if (step && !bulkIndex.IsEmpty()) {
        ArchiveWriter indexBytes(allocator, SectionLimits());
        step = indexBytes.WriteU32(static_cast<uint32>(bulkIndex.Size()));
        for (usize index = 0; step && index < bulkIndex.Size(); ++index) {
            const PackageBulkEntry& entry = bulkIndex[index];
            step = indexBytes.WriteU32(entry.bulkId);
            if (step) {
                step = indexBytes.WriteU32(entry.flags);
            }

            if (step) {
                step = indexBytes.WriteU64(entry.offset);
            }

            if (step) {
                step = indexBytes.WriteU64(entry.storedBytes);
            }

            if (step) {
                step = indexBytes.WriteU64(entry.rawBytes);
            }

            if (step) {
                step = indexBytes.WriteU32(static_cast<uint32>(entry.codec));
            }

            if (step) {
                step = indexBytes.WriteU32(entry.crc32);
            }

            if (step) {
                step = indexBytes.WriteRaw(Span<const uint8>(entry.hash.bytes, ContentHash::Bytes));
            }
        }

        if (step) {
            step = out.WriteSection(PackageSectionKind::BulkIndex, indexBytes.View());
        }
    }

    if (step && !sidecar.section.IsEmpty()) {
        step = out.WriteSection(PackageSectionKind::Sidecar, sidecar.section.View());
    }

    if (step && !optionalSidecar.section.IsEmpty()) {
        step =
            out.WriteSection(PackageSectionKind::OptionalSidecar, optionalSidecar.section.View());
    }

    if (step) {
        step = out.Pad(PackageSectionAlignment);
    }

    if (!step) {
        return Result<Out>::Failure(step.Error());
    }

    const Span<const PackageSectionEntry> sections = out.Sections();
    const uint64 tableOffset = out.Position();
    Array<uint8> table(allocator);
    if (auto grown = table.TryResize(PackageSectionEntryBytes * sections.Size() + 4); !grown) {
        return Result<Out>::Failure(grown.Error());
    }

    for (usize index = 0; index < sections.Size(); ++index) {
        uint8* row = table.Data() + PackageSectionEntryBytes * index;
        const PackageSectionEntry& entry = sections[index];
        StoreLittleEndian<uint32>(row, static_cast<uint32>(entry.kind));
        StoreLittleEndian<uint32>(row + 4, entry.flags);
        StoreLittleEndian<uint64>(row + 8, entry.offset);
        StoreLittleEndian<uint64>(row + 16, entry.bytes);
        StoreLittleEndian<uint32>(row + 24, entry.crc32);
        StoreLittleEndian<uint32>(row + 28, entry.schemaVersion);
    }

    const usize tableBytes = PackageSectionEntryBytes * sections.Size();
    StoreLittleEndian<uint32>(table.Data() + tableBytes,
                              Crc32(Span<const uint8>(table.Data(), tableBytes)));
    if (auto appended = out.Append(table.View()); !appended) {
        return Result<Out>::Failure(appended.Error());
    }

    uint8 header[PackageHeaderBytes] = {};
    for (usize index = 0; index < 4; ++index) {
        header[index] = PackageMagic[index];
    }

    StoreLittleEndian<uint16>(header + 4, PackageFormatVersion);
    StoreLittleEndian<uint16>(header + 6, static_cast<uint16>(PackageHeaderBytes));
    StoreLittleEndian<uint32>(header + 8, static_cast<uint32>(options.kind));
    StoreLittleEndian<uint32>(header + 12, static_cast<uint32>(sections.Size()));
    StoreLittleEndian<uint64>(header + 16, tableOffset);
    StoreLittleEndian<uint64>(header + 24, out.Position());
    StoreLittleEndian<uint64>(header + 32, selfId.value.high);
    StoreLittleEndian<uint64>(header + 40, selfId.value.low);
    StoreLittleEndian<uint32>(header + 48, alignment);
    StoreLittleEndian<uint32>(header + 60, Crc32(Span<const uint8>(header, 60)));
    if (auto patched = sink.WriteAt(0, Span<const uint8>(header, PackageHeaderBytes)); !patched) {
        return Result<Out>::Failure(patched.Error());
    }

    PackageWriteResult result(allocator);
    result.fileBytes = out.Position();
    result.sidecarBytes = sidecar.fileBytes;
    result.sidecarHash = sidecar.hash;
    result.optionalSidecarBytes = optionalSidecar.fileBytes;
    result.optionalSidecarHash = optionalSidecar.hash;
    result.reissuedTexts = hooks.ReissuedTexts();
    result.excludedReferences = hooks.ExcludedReferences();
    ContentHasher fingerprint;
    fingerprint.Update(Span<const uint8>(header, PackageHeaderBytes));
    fingerprint.Update(table.View());
    result.fingerprint.digest = fingerprint.Finish();
    for (usize index = 0; index < hooks.Bulk().Size(); ++index) {
        if (auto pushed = result.bulkRemap.TryPushBack(BulkRemapEntry{
                hooks.Bulk()[index].original.bulkId, static_cast<uint32>(index + 1)});
            !pushed) {
            return Result<Out>::Failure(pushed.Error());
        }
    }

    return Result<Out>::Success(Move(result));
}

Result<void> CollectPackageHardDependencies(Allocator& allocator, ObjectRegistry& registry,
                                            const ObjectAccessContext& access, ObjectHandle package,
                                            PackageKind kind,
                                            Span<const ObjectHandle> excludedObjects,
                                            Array<AssetId>& out) noexcept {
    // 검사는 WritePackage와 같다(종류, 에디터 데이터 없는 빌드의 에디터 쓰기, 에디터 쓰기의 뺄
    // 객체).
    if (kind != PackageKind::Editor && kind != PackageKind::Cooked) {
        return InvalidOption<void>();
    }

    if (kind == PackageKind::Editor && !ROCKS_WITH_EDITOR_DATA) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (kind == PackageKind::Editor && !excludedObjects.IsEmpty()) {
        return InvalidOption<void>();
    }

    auto self = PackageIdOf(registry, access, package);
    if (!self) {
        return Result<void>::Failure(self.Error());
    }

    if (self.Value().IsNull()) {
        return InvalidOption<void>();
    }

    HashSet<ObjectHandle> excluded(allocator);
    if (auto built = BuildExcludedSet(registry, access, package, excludedObjects, excluded);
        !built) {
        return built;
    }

    const uint32 unsaveableMask = PackageUnsaveableMask(kind);
    ExportSet exportSet(allocator);
    if (auto collected = CollectExportSet(allocator, registry, access, package, unsaveableMask,
                                          excluded, exportSet);
        !collected) {
        return collected;
    }

    // 참조만 저장한다(AssetSystem 10.6.3절 — baseline None, 프로파일 값 치환 없음). 외부 참조
    // 집합은 쓰기의 Cooked·Editor 차이 저장과 같다(차이 생략은 외부 참조가 있는 값을 생략하지
    // 않는다).
    WriterHooks hooks(allocator, registry, access, package, self.Value(), self.Value());
    hooks.SetExcludedObjects(excluded.IsEmpty() ? nullptr : &excluded);
    ObjectGraphSaveOptions save = MakePackageSaveOptions(kind, unsaveableMask, false, hooks);
    save.referencesOnly = true;
    auto saved = SaveObjectGraphSet(allocator, registry, access, exportSet.exports.View(), save);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    const Span<const GraphExternal> externals = saved.Value().Externals();
    Array<DependencyUse> uses(allocator);
    if (auto reserved = uses.TryReserve(externals.Size()); !reserved) {
        return reserved;
    }

    for (const GraphExternal& external : externals) {
        // 대상은 다른 패키지의 대표 에셋 아래 객체다(writer hook이 Import를 고른 것만 온다).
        auto outermost = registry.GetOutermost(access, external.target);
        ROCKS_ASSERT(outermost.IsOk());
        auto asset = PackageIdOf(registry, access, outermost.Value());
        ROCKS_ASSERT(asset.IsOk());
        if (asset.Value().IsNull()) {
            return InvalidOption<void>();
        }

        DependencyUse use;
        use.asset = asset.Value();
        use.hard = true;
        use.editorOnly = (external.commonFlags & PackageWriterEditorOnlyFlag) != 0;
        use.required = external.required;
        (void)uses.TryPushBack(use);
    }

    Array<PackageDependencyEntry> dependencies(allocator);
    if (auto merged = MergeDependencyUses(allocator, uses.View(), self.Value(), dependencies);
        !merged) {
        return merged;
    }

    // 합친 항목은 (assetId, kind) 순이라 Hard만 골라도 정렬돼 있다.
    out.Clear();
    for (const PackageDependencyEntry& entry : dependencies) {
        if (entry.kind == PackageDependencyKind::Hard) {
            if (auto pushed = out.TryPushBack(entry.asset); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

AssetId RemapPackageAssetId(Span<const PackageAssetRemap> table, AssetId asset) noexcept {
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(table[middle].from.value, asset.value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < table.Size() && table[low].from == asset ? table[low].to : asset;
}

} // namespace rocks
