#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Platform/File.h>
#include <Platform/Sync.h>
#include <TextCatalog/CatalogFiles.h>

// 실행 중 언어 서비스다(Docs/Design/Localization 8.3절, LZ3d1). 언어 사슬의 catalog를 읽어 해석
// 문맥으로 게시하고, 바뀌면 알린다. UI는 이것을 TextContextProvider로만 본다.
namespace rocks {

// TextServiceDesc::roots의 최대 수다(엔진·프로젝트·플러그인 Localization 폴더).
inline constexpr usize MaxTextCatalogRoots = 64;

// 루트 하나 바로 아래 폴더(원문 언어 폴더·언어 폴더와 그 밖의 폴더 모두)의 최대 수다. 넘으면
// SetCulture가 Error 로그와 함께 CapacityExceeded다.
inline constexpr usize MaxTextCatalogRootFolders = 256;

// TextService가 catalog를 읽는 곳이다.
struct TextServiceDesc {
    // Localization 폴더 목록이다(엔진·프로젝트·플러그인 순으로 앞이 먼저 — ReadCultureCatalog의
    // roots). Create가 복사한다.
    Span<const StringView> roots;
    // 파일 시스템이다. nullptr이면 platform::PhysicalFileSystem()이다. 서비스보다 오래 살아야 한다.
    platform::FileSystem* files = nullptr;
    // 확정 전 항목을 어떻게 다룰지다(7.8절 — 개발 빌드는 Preview).
    TextCatalogReadMode mode = TextCatalogReadMode::Preview;
};

// 언어 하나의 해석 문맥을 게시하는 서비스다. 원문 언어(en, TextContextSnapshot::Source)로 시작하고
// SetCulture로 언어를 바꾼다. 데이터는 문구 allocator(TextAllocator)에 둔다.
//
// 스레드: Create·SetCulture·Culture·OnTextRevisionChanged 등록과 알림은 게임 스레드다. Acquire는
// 어느 스레드에서 불러도 된다(게시 중이면 이전 문맥이나 새 문맥 하나를 받는다). 이미 받은 문맥은
// 서비스가 사라져도 유효하다.
//
// 사용 예:
//   const StringView roots[] = {"Engine/Content/Localization", "Game/Content/Localization"};
//   TextServiceDesc desc;
//   desc.roots = Span<const StringView>(roots);
//   auto service = TextService::Create(desc);
//   if (!service) { return service.Error(); }
//   if (auto changed = service.Value()->SetCulture("ko"); !changed) {
//       Log::Warning(LogGame, "Culture ko is not available ({Error})",
//       ErrorCodeName(changed.Error()));
//   }
//   // 실패해도 원문 언어 문맥으로 설치할 수 있다. 범위는 서비스보다 먼저 닫힌다.
//   TextContextProviderScope installed(service.Value().Get());
class ROCKS_TEXTCATALOG_API TextService final : public TextContextProvider {
    // Create만 만들 수 있게 하는 표지다(UniquePtr::TryMake가 생성자를 부른다).
    struct ConstructionKey {
        explicit ConstructionKey() noexcept = default;
    };

public:
    // 원문 언어(Culture() "en", Acquire()는 TextContextSnapshot::Source())로 시작하는 서비스를
    // 만든다. desc.roots는 복사한다. 오류: 빈 root InvalidArgument, root가 MaxTextCatalogRoots보다
    // 많음 CapacityExceeded, 할당 실패(ScopedTextAllocatorOverride 아래에서만 — 기본 문구
    // allocator는 Fatal).
    static Result<UniquePtr<TextService>> Create(const TextServiceDesc& desc) noexcept;

    // Create만 쓴다(ConstructionKey는 밖에서 만들 수 없다).
    TextService(ConstructionKey key, const TextServiceDesc& desc) noexcept;
    ~TextService() noexcept override;

    // 언어를 culture로 바꾼다(8.3절 "SetCulture 순서"). 루트에서 언어 폴더를 찾아 사슬 순서로
    // 고르고 폴더마다 ReadCultureCatalog로 읽어 새 문맥(새 revision)을 게시한 뒤
    // OnTextRevisionChanged를 부른다. 읽기 진단은 로그로 남긴다. 같은 언어로 다시 불러도 다시 읽어
    // 게시한다. 맞는 폴더가 없으면 확장형의 언어가 원문 언어(en — und 포함)일 때만 원문 문맥이다.
    // 정규화 표기가 아니거나 태그가 아니거나 CLDR 표에 없는 언어의 폴더는 Warning을 남기고 뺀다.
    // 정규화 표기와 대소문자만 다른 폴더(KO, EN)는 Error 로그와 함께 InvalidArgument다(대소문자를
    // 가리지 않는 파일 시스템에서는 그 폴더가 읽히므로 건너뛸 수 없다).
    //
    // 오류(실패하면 언어·문맥은 그대로이고 알리지 않는다): 빈 값·태그 문법·대소문자만 다른 폴더
    // InvalidArgument, 태그가
    // MaxCultureTagBytes를 넘음 CapacityExceeded, CLDR 표에 없는 언어 Unsupported, 그 언어의 언어
    // 폴더가 없음 NotFound, 루트 하나 바로 아래 폴더가 MaxTextCatalogRootFolders를 넘음
    // CapacityExceeded, ReadCultureCatalog·SelectCultureFolders·TextContextSnapshot::Create의 오류
    // (같은 키 다른 원문 AlreadyExists, IO 오류, catalog 한도 CapacityExceeded, 할당 실패).
    Result<void> SetCulture(StringView culture) noexcept;

    // 지금 언어의 정규화 표기다(요청한 태그 — 고른 폴더가 아니다. 처음은 "en"). 다음 SetCulture
    // 성공까지 유효하다.
    StringView Culture() const noexcept;

    // 지금 게시한 문맥이다(늘 유효하다). 어느 스레드에서 불러도 된다. 받은 문맥은 서비스와 다음
    // 게시보다 오래 살아도 유효하다.
    TextContextSnapshot Acquire() const noexcept override;
    // SetCulture가 성공할 때마다 게임 스레드에서 새 문맥의 revision으로 부른다. 등록·제거는 게임
    // 스레드에서 하고, 등록한 쪽은 서비스보다 먼저 Remove한다(delegate는 서비스가 소유한다).
    MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept override;

private:
    Result<void> FindCultureFolders(Array<CultureTag>& folders) const noexcept;
    Result<void> FindRootFolders(StringView root, Array<CultureTag>& folders) const noexcept;

    platform::FileSystem& files_;
    TextCatalogReadMode mode_;
    Array<String> roots_;
    Array<StringView> rootViews_;
    CultureTag culture_;
    MulticastDelegate<void(uint64)> changed_;
    mutable platform::Mutex gate_;
    TextContextSnapshot current_;
};

} // namespace rocks
