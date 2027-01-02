#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <PlumeCompiler/PlumeCollectionResolver.h>
#include <PlumeCompiler/PlumeResolvedCollection.h>
#include <PlumeCompiler/PlumeUserParameterDecl.h>

#include "PlumeCookCollectionUse.h"

// 쿠킹 컬렉션 찾기다(Docs/Design/Plume/12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md
// 12.11.9절). 시스템 컴파일이 "NPC.<namespace>.<이름>"으로 읽는 매개변수 컬렉션을 쿠킹 의존
// 패키지에서 찾는다. 색인 따라가기(CollectPlumeCookCollectionReads)가 모은 namespace를 Open에서
// 미리 열고, 컴파일 동안은 연 것으로만 답한다(opener 계약 — 열기 뒤 이전 Borrow를 쓰지 않는다).
//
// 사용 예(처리기 Cook — 요청을 만들기 전에 연다):
//   PlumeCookCollectionResolver collections(allocator, registry, access, *context.dependencies,
//                                           owner, context.index, context.entry,
//                                           context.excluded);
//   if (auto opened = collections.Open(reads); !opened) { ... }
//   inputs.collections = &collections;
//
// 수명: registry·opener보다 먼저 없앤다. 컴파일 결과를 다 쓴 뒤 없앤다(선언 배열을 쥔다).
// 스레드: registry 소유 스레드(쿠킹 실행기) 전용이다.
namespace rocks {

struct PlumeCookCollectionReads;

class ROCKS_PLUMECOOK_API PlumeCookCollectionResolver final : public PlumeCollectionResolver {
public:
    // owner는 로그에 쓰는 쿠킹 대상 id다. index·ownerEntry가 null이면 미리 열 것이 없다(모든
    // 답이 잘못됨). excluded는 쿠킹에서 뺀 에셋(id 순 — CookContext::excluded)이다.
    PlumeCookCollectionResolver(Allocator& allocator, ObjectRegistry& registry,
                                const ObjectAccessContext& access, CookDependencyOpener& opener,
                                AssetId owner, const AssetIndex* index,
                                const AssetIndexEntry* ownerEntry,
                                Span<const AssetId> excluded) noexcept;

    // reads의 namespace마다 색인 태그 PlumeCollectionNamespace로 컬렉션을 찾아 연다(다른 객체를
    // 빌리지 않은 자리에서 부른다). 없음·겹침·잘못됨은 그 namespace의 답으로 남기고(원인 로그)
    // 계속한다. 오류: 할당 실패.
    Result<void> Open(const PlumeCookCollectionReads& reads) noexcept;

    // 미리 연 답이다(namespace는 ASCII 대소문자 무시). 오류: 없음 NotFound, 겹침 AlreadyExists,
    // 잘못됨·미리 열지 않음·색인 없음 CorruptData(Error 로그 — 같은 namespace는 한 번).
    Result<PlumeResolvedCollection>
    ResolveCollection(StringView collectionNamespace) const noexcept override;

    // 찾은 컬렉션의 객체·포트 타입 매개변수의 실제 객체다(컴파일 동안 포트 이미터 의존에 쓴다).
    Span<const PlumeCookCollectionPort> Ports() const noexcept {
        return ports_.View();
    }

    // 찾은 컬렉션의 에셋·대표 객체와 포트 객체다(쿠킹이 parameterCollections·포트 검사에 쓴다).
    // 찾기를 없애기 전에 옮겨 둔다.
    Result<void> CopyUse(PlumeCookCollectionUse& out) const noexcept;

private:
    struct Opened {
        explicit Opened(Allocator& allocator) noexcept : space(allocator), parameters(allocator) {
        }

        // 색인 태그 값(ASCII 소문자)이다.
        String space;
        ErrorCode error = ErrorCode::None;
        AssetId asset;
        ObjectHandle collection;
        Name collectionNamespace;
        Array<PlumeUserParameterDecl> parameters;
    };

    Result<void> OpenOne(StringView space) noexcept;
    Result<void> ReadCollection(Opened& entry) noexcept;
    Result<void> ReadPorts(const Opened& entry) noexcept;
    // sourceMaterialCollection 연결을 검사한다(12.13.5절). 타입 다름은 Error와 entry.error.
    Result<void> CheckMaterialLink(Opened& entry) noexcept;
    void LogOnce(StringView space, StringView reason) const noexcept;

    Allocator* allocator_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    CookDependencyOpener* opener_;
    AssetId owner_;
    const AssetIndex* index_;
    const AssetIndexEntry* ownerEntry_;
    Span<const AssetId> excluded_;
    bool allMarked_ = true;
    Array<Opened> opened_;
    Array<PlumeCookCollectionPort> ports_;
    // Error 로그를 남긴 미리 열지 않은 namespace다(같은 것을 거듭 알리지 않는다).
    mutable Array<String> logged_;
};

} // namespace rocks
