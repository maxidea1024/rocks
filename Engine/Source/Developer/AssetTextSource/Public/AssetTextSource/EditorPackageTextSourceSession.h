#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectAccessContext.h>

// text-sync 명령 모드의 편집 패키지 에셋 공급 세션이다(Docs/Design/Localization 7.3절
// "LZ5c3d2d3b 구현 규칙"). 엔진 폴더와 프로젝트 폴더로 레이아웃·이름 pool·읽기 전용 AssetService를
// 만들고 그 위의 EditorPackageTextSource를 담는다. 편집기 셸 없이 파일에 저장된 문구만 모을 때
// 쓴다(Strata 명령 모드의 text-sync).
//
// 사용 예(RunStrataTextSync):
//   auto session = EditorPackageTextSourceSession::Create(types, projectRoot);
//   if (!session) { ... }
//   TextSyncCommandContext context{&types, &session.Value()->Source()};
//   auto ran = RunTextSyncCommand(&context, args, output);
//   session.Value().Reset();   // types를 닫기 전에
//
// 수명: types를 빌린다. 세션은 types보다 먼저 사라져야 한다(공급의 prefab 원형 캐시가 형 lease를
// 쥔다). 스레드: 만든 스레드 전용이다.
namespace rocks {

class EditorPackageTextSource;
class ProjectLayout;
class TypeRegistry;

// 세션 서비스 집합의 Registry 문맥이다(다른 에셋 세션의 문맥과 다르다).
inline constexpr ContextId EditorPackageTextSourceContext{0x4153544245505453ull, 1};

class ROCKS_ASSETTEXTSOURCE_API EditorPackageTextSourceSession final {
    struct CreateTag {
        explicit CreateTag() = default;
    };

public:
    // 세션을 만든다. projectRoot는 프로젝트 폴더(`*.rocksproject`가 있는 곳) 또는 그 기술자
    // 파일이고 위로 올라가 찾지 않는다(ResolveProjectArgument). 비면 엔진 전용 세션이다(마운트
    // `/Engine`만). 엔진 폴더는 FindEngineDirectory(`--engine-dir` 재정의 포함)로 찾는다. 세션의
    // 이름 pool을 열고, 서비스는 hooks 없이 물리 파일 시스템의 편집 패키지를 읽으며(지금 엔진보다
    // 새 엔진이 저장한 패키지는 NewerVersion) 색인 캐시는 읽기만 한다.
    //
    // 오류: 엔진 폴더를 못 찾음 NotFound 등 그 오류. projectRoot를 풀지 못함 — 기술자 없음·경로
    // 없음 NotFound, 파일 시스템 오류 — 은 Error 로그 뒤 그 오류(오타로 빈 열거를 만들어 번역을
    // 지우지 않게). 레이아웃 오류(InvalidArgument 등), 이름 pool 초기화 오류, 서비스 초기화 오류,
    // 할당 실패. 실패면 만든 것을 모두 버린다.
    static Result<UniquePtr<EditorPackageTextSourceSession>>
    Create(TypeRegistry& types, StringView projectRoot) noexcept;

    ~EditorPackageTextSourceSession();

    EditorPackageTextSourceSession(const EditorPackageTextSourceSession&) = delete;
    EditorPackageTextSourceSession& operator=(const EditorPackageTextSourceSession&) = delete;

    // 세션의 에셋 공급이다(TextSyncCommandContext::assets에 건다 — 세션이 쥔다).
    EditorPackageTextSource& Source() noexcept;

    // 세션의 프로젝트 레이아웃이다(마운트와 그 Content 폴더 — 세션이 쥔다).
    const ProjectLayout& Layout() const noexcept;

    struct Impl;

    // Create 전용이다(UniquePtr::TryMake가 부른다). 직접 부를 수 없다.
    EditorPackageTextSourceSession(CreateTag, UniquePtr<Impl> impl) noexcept;

private:
    UniquePtr<Impl> impl_;
};

} // namespace rocks
