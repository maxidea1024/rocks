#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <LevelAssets/LevelBody.h>
#include <AssetNugget/ScriptClassCookSource.h>
#include <Object/SoftObjectRef.h>
#include <WorldBody/WorldBody.h>

// 레벨 쿠킹이 본문마다 하는 일이다. 주 본문과 스트리밍 셀 본문이 함께 쓴다
// (Docs/Design/LevelPackage 4.1절, Docs/Design/WorldStreaming 3.6절).
namespace rocks::level_detail {

// 실패 진단(asset = 쿠킹하는 레벨)을 context에 두고 error를 돌려준다. 할당 실패는 진단 코드를
// 두지 않는다.
Result<void> LevelCookFail(CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                           AssetId related) noexcept;

// 관련 에셋이 없는 실패다.
Result<void> LevelCookFail(CookContext& context, AssetDiagnosticCode code,
                           ErrorCode error) noexcept;

// 쿠킹 보고서에 레벨의 경고 하나를 더한다(받는 곳이 없으면 버린다). 오류: OutOfMemory.
Result<void> PushLevelCookWarning(CookContext& context, AssetDiagnosticCode code, AssetId related,
                                  ErrorCode error) noexcept;

// 본문 하나가 쓰는 에셋이다.
struct LevelCookReferences {
    explicit LevelCookReferences(Allocator& allocator) noexcept
        : targets(allocator), assets(allocator), soft(allocator) {
    }

    // 본문과 함께 상주해야 하는 객체와 그 Soft 값이다(같은 순서·크기).
    Array<ObjectHandle> targets;
    Array<SoftObjectRef<>> assets;
    // 함께 읽지 않는 대상이다.
    Array<SoftObjectRef<>> soft;
};

// 쿠킹한 본문 body의 노드 형과 값이 고른 클래스, placementTypes(배치가 만들 수 있는 타입)를
// context.bodyTypes에 더한다(null이면 아무것도 하지 않는다 — BuildTargets 3.15절 BD66). 주 본문과
// 셀 본문마다 부른다. 오류(진단은 context): 할당 실패.
Result<void> AppendCookedBodyTypes(CookContext& context, Span<const TypeId> placementTypes,
                                   const LevelBodyEncodeResult& body) noexcept;

// 본문의 Soft 쓰임을 쿠킹 색인으로 다시 분류한다(LevelPackage 2.4절 — 저장과 같은 규칙). 레벨
// 하나의 본문들을 차례로 넘기면 없는 대상의 경고를 되풀이하지 않는다.
class LevelCookReferenceReader {
public:
    explicit LevelCookReferenceReader(CookContext& context) noexcept
        : context_(context), dependencies_(*context.allocator), missing_(*context.allocator) {
    }

    // 본문에 합친 다른 레벨의 저장 의존도 받는다(Docs/Design/WorldStreaming 3.8절 7 — 허용 집합 =
    // 바깥 레벨 ∪ 구운 레벨). 첫 Read 앞에 부른다. 오류(진단은 context): 할당 실패.
    Result<void> AddLevel(const AssetIndexEntry& entry) noexcept;

    // uses의 의존을 out에 채운다. 색인에 없는 대상과 에셋 안에 없는 객체는 Warning이고 빠진다.
    // 오류(진단은 context):
    // 저장한 의존 표에 없는 대상·Required 대상 없음 MissingDependency, 의존 열기 오류, 할당 실패.
    Result<void> Read(Span<const WorldBodySoftUse> uses, LevelCookReferences& out) noexcept;

    // body의 노드 형·고른 클래스(classUses)와 placementTypes(배치가 만들 수 있는 타입)의 Sparks
    // 클래스가 함수에서 쓰는 하드 에셋을 body.softUses에 더하고, 저장한 Hard 의존처럼 받아들인다
    // (AppendCookDependencies가 쿠커에 이미 알린 에셋이다). 그 본문의 Read 전에 부른다. scripts가
    // null이면 아무것도 하지 않는다. 오류(진단은 context): 할당 실패.
    Result<void> AddScriptAssets(const ScriptClassCookSource* scripts,
                                 Span<const TypeId> placementTypes,
                                 LevelBodyEncodeResult& body) noexcept;

private:
    Result<void> ReadDependencies() noexcept;
    bool HasDependency(AssetId asset, bool soft) const noexcept;
    Result<void> NoteMissing(const SoftObjectRef<>& value, usize known) noexcept;
    // value의 객체다. 에셋 안에 그 객체가 없으면 null이다.
    Result<ObjectHandle> FindTarget(const SoftObjectRef<>& value) noexcept;
    Result<void> AddHard(const SoftObjectRef<>& value, ObjectHandle target,
                         LevelCookReferences& out) noexcept;

    CookContext& context_;
    // 레벨과 구운 레벨이 저장한 Hard·Soft 의존과 AddScriptAssets가 더한 에셋이고 값은 Hard가
    // 있는지다. 저장한 것은 첫 사용이 채운다.
    HashMap<Guid, bool> dependencies_;
    bool dependenciesRead_ = false;
    // 경고한 없는 대상이다.
    Array<AssetId> missing_;
};

// 쿠킹 패키지에 둔 본문 byte다.
struct LevelCookBody {
    BulkDataRef data{};
    WorldBodyCodec codec = WorldBodyCodec::None;
    uint64 rawBytes = 0;
};

// bytes를 bulk에 Sidecar 배치로 더한다. packBulk면 Zstd로 압축해 packed에 둔 것을 더한다
// (sidecar 항목은 압축이 없으므로 본문 자체를 압축한다 — LevelPackage 2.6절). bytes와 packed는
// 쿠킹 패키지를 다 쓸 때까지 산다. 오류: 압축·bulk 오류, 할당 실패(진단은 호출자 몫).
Result<LevelCookBody> PlaceLevelCookBody(Span<const uint8> bytes, bool packBulk,
                                         Array<uint8>& packed,
                                         CookChainedBulkSource& bulk) noexcept;

} // namespace rocks::level_detail
