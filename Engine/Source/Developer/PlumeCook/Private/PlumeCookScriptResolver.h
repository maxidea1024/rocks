#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeScriptVersion.h>
#include <PlumeCompiler/PlumeCompileVariable.h>
#include <PlumeCompiler/PlumeScriptResolver.h>

#include "PlumeCookResolvedVersion.h"

// 쿠킹 해석기다(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md 8.22.12절
// PU5h3b2, 06.12.16-AddVelocity.ko.md의 "쿠킹 resolver"). 시스템 컴파일이 부르는
// 스크립트(모듈·함수· 동적 입력)를 쿠킹 의존 패키지에서 찾는다.
//
// 사용 예(처리기 Cook — 컴파일 전에 열고, 컴파일 동안 해석기를 쥔다):
//   PlumeCookScriptResolver resolver(allocator, registry, access, *context.dependencies, asset,
//                                    context.index);
//   if (auto opened = resolver.Open(roots); !opened) { ... }
//   inputs.scripts = &resolver;
//
// 수명: registry·opener보다 먼저 없앤다. Borrow·변수 목록을 쥐므로 컴파일 결과를 다 쓴 뒤 없앤다.
// 스레드: registry 소유 스레드(쿠킹 실행기) 전용이다.
namespace rocks {

class PlumeCookScriptResolver final : public PlumeScriptResolver {
public:
    // owner는 로그에 쓰는 쿠킹 대상 id다. index는 폐기 추천 스크립트의 경로를 찾는 쿠킹 색인이다
    // (null이거나 색인에 없으면 경로 대신 에셋 id 글 — 09.21.14절 PUD393).
    PlumeCookScriptResolver(Allocator& allocator, ObjectRegistry& registry,
                            const ObjectAccessContext& access, CookDependencyOpener& opener,
                            AssetId owner, const AssetIndex* index = nullptr) noexcept;

    // roots와, 연 스크립트의 버전 그래프가 부르는 스크립트를 새 id가 없을 때까지 연다(Open은 다른
    // 객체를 빌리지 않은 동안 부른다 — 원본 재구성 hook까지 부르는 트랜잭션이다). 열기 실패는 그
    // id의 오류로 남기고(해석 때 그 오류) 계속한다. 오류: 할당 실패, 연 스크립트 그래프의 Record
    // 손상.
    Result<void> Open(Span<const Guid> roots) noexcept;

    // 연 script의 version 그래프와 변수 목록이다(빈 version은 노출 버전). 그래프는 포트 함수 호출
    // 판을 올린 사본일 수 있다(9.7.4절 PUD405 — 자산은 그대로). 오류: 열지 않았거나
    // 열기 실패는 그 오류(열지 않음 NotFound), 대표 객체가 PlumeScript가 아님 TypeMismatch, 버전
    // 없음·모르는 변수 타입 NotFound(모두 Warning 로그), 할당 실패 OutOfMemory.
    Result<PlumeResolvedScript> ResolveScript(AssetId script, Guid version) const noexcept override;

    // 연 스크립트 수다(시험).
    usize OpenedCount() const noexcept {
        return opened_.Size();
    }

    // 푼 스크립트 판 기록이다((script, 고른 판)마다 한 번, 처음 푼 차례). 해석기를 없애기 전에
    // 옮겨 둔다(포트 객체 사본의 주인 찾기 — 9.9.6절).
    Span<const PlumeCookResolvedVersion> ResolvedVersions() const noexcept {
        return versions_.View();
    }

private:
    struct Opened {
        AssetId id;
        ObjectHandle script;
        ErrorCode error = ErrorCode::None;
    };

    struct Resolved {
        explicit Resolved(Allocator& allocator) noexcept
            : variables(allocator), recommendation(allocator) {
        }

        AssetId id;
        Guid version;
        Borrow<PlumeScript> script;
        Borrow<PlumeScriptVersion> borrow;
        Array<PlumeCompileVariable> variables;
        // 폐기 추천 스크립트의 경로 글이다(없으면 빈 글).
        String recommendation;
        // 포트 함수 호출을 서술 판으로 올린 그래프 사본이다(09.7.4절 PUD405 — 자산은 그대로).
        // 올릴 노드가 없으면 비고 해석 결과는 판 그래프를 가리킨다.
        UniquePtr<nodegraph::GraphDocument> upgraded;
    };

    const Opened* FindOpened(AssetId id) const noexcept;
    Result<void> OpenOne(AssetId id, Array<Guid>& pending) noexcept;
    Result<void> FindRecommendation(const PlumeScriptVersion& version, String& out) const noexcept;
    static PlumeResolvedScript MakeResolved(const Resolved& entry,
                                            const PlumeScriptVersion& version) noexcept;
    Result<PlumeResolvedScript> Fail(AssetId script, Guid version, StringView reason,
                                     ErrorCode error) const noexcept;

    Allocator* allocator_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    CookDependencyOpener* opener_;
    AssetId owner_;
    const AssetIndex* index_;
    Array<Opened> opened_;
    mutable Array<Resolved> resolved_;
    mutable Array<PlumeCookResolvedVersion> versions_;
};

} // namespace rocks
