#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <LocalizationTools/TextSync.h>

// 리플렉션 등록부에서 메타데이터 문구를 모은다(Docs/Design/Localization 7.3절 "LZ5a2d1 구현
// 규칙"). 모듈마다 그 모듈에 귀속된 타입(안정 ID 등록 파일 `<모듈>.rocksids.json`의 type 항목)의
// 표시 이름·도움말·범주 경로를 `TextSyncDomain` 하나로 만든다. 결과는 `TextSyncRoot::
// metadataDomains`에 넣어 `SyncTextFiles`(TextSyncMetadata::Sync)에 넘긴다.
//
// 사용 예:
//   MetadataGatherModule animation;
//   (void)animation.name.TryAssign("Animation");
//   (void)animation.idsFile.TryAssign("Engine/Source/Runtime/Animation/Animation.rocksids.json");
//   // animation.types에 귀속 파일의 type 항목(TypeId와 이름)을 넣는다.
//   Array<TextSyncDomain> domains(allocator);
//   Array<MetadataGatherProblem> problems(allocator);
//   if (auto gathered = GatherMetadataTexts(registry.Types(),
//                                           Span<const MetadataGatherModule>(&animation, 1),
//                                           domains, problems);
//       !gathered) { /* 할당 실패·등록부 목록 실패 */ }
//   if (!problems.IsEmpty()) { /* 모두 보고 — Sync로 부르지 않는다 */ }
namespace rocks {

class TypeRegistry;

// 모듈에 귀속된 타입 하나다. id는 TypeId, name은 귀속 파일에 적힌 C++ 한정 이름이다(등록부에 없을
// 때 오류 메시지에 쓴다).
struct MetadataGatherType {
    ROCKS_LOCALIZATIONTOOLS_API MetadataGatherType() noexcept;

    Guid id{};
    String name;
};

// 모듈 하나의 입력이다. name은 domain 이름(원문 언어 파일 `en/Meta/<name>.json5`), idsFile은 귀속
// 파일의 보이는 경로(모은 문구의 `file` — 행은 0)다.
struct MetadataGatherModule {
    ROCKS_LOCALIZATIONTOOLS_API MetadataGatherModule() noexcept;

    String name;
    String idsFile;
    Array<MetadataGatherType> types;
};

// 모으지 못한 항목 하나다. module은 모듈 이름, context는 그 항목의 문맥(타입이면 귀속 파일의 타입
// 이름, 범주면 `Category <경로>`), error는 원인이다: 등록부에 없는 타입 NotFound, 앞선 모듈·자리에
// 이미 귀속된 타입 AlreadyExists(처음 쓰임만 모은다), 열지 못한 타입·기반 타입은 lease 오류,
// CategoryText가 받지 않는 범주 경로는 그 오류. 메시지 문장은 호출하는 쪽(호스트 명령)이 짓는다.
struct MetadataGatherProblem {
    ROCKS_LOCALIZATIONTOOLS_API MetadataGatherProblem() noexcept;

    String module;
    String context;
    ErrorCode error = ErrorCode::None;
};

// 모듈마다 메타데이터 문구를 모은다. out은 비우고 입력 순서대로 모듈마다 domain 하나를
// 넣는다(문구가 없는 모듈도 — 빈 domain은 파일을 만들지 않는다). problems도 비우고 모으지 못한
// 항목을 모두 넣는다(남은 항목은 계속 모은다). problems가 비지 않으면 호출하는 쪽은 메타데이터
// 범위를 Sync로 맞추지 않는다(빠진 모듈의 번역이 Retired로 가지 않게).
//
// 인자: types는 호출 동안 다른 스레드가 바꾸지 않는 등록부(등록한 스레드에서 부른다), modules는
// 모듈 목록이다(이름이 ASCII 대소문자를 무시해도 겹치지 않는다 — 원문 언어 파일 이름이 된다).
//
// 오류: 할당 실패, 등록부 목록 실패(TypeRegistry::ListTypeVersions의 오류), 대소문자를 무시해
// 이름이 겹치는 모듈 InvalidArgument. 실패하면 out·problems는 비어 있다.
//
// 수명: 결과 문자열은 문구 allocator(TextAllocator)가 가진다. 등록부의 schema를 붙잡지 않는다.
ROCKS_LOCALIZATIONTOOLS_API Result<void>
GatherMetadataTexts(TypeRegistry& types, Span<const MetadataGatherModule> modules,
                    Array<TextSyncDomain>& out, Array<MetadataGatherProblem>& problems) noexcept;

} // namespace rocks
