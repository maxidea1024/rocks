#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <HlodBuildInterface/HlodBuilder.h>

namespace rocks {

// 이름마다의 빌더다(Docs/Design/Hlod 4.1절). HlodBuildInterface 모듈이 호스트 서비스로 올린다.
// 빌더를 가진 모듈이 Startup에서 Add, Shutdown에서 Remove한다. 로더 스레드에서만 고친다.
//
// 사용 예(빌더를 가진 모듈):
//   if (auto added = builders->Add(builder_); !added) { return added; }
// 사용 예(굽기):
//   const HlodBuilder* builder = builders->Find(name);
//   if (builder == nullptr) { ... HlodBuilderMissing ... }
class ROCKS_HLODBUILDINTERFACE_API HlodBuilderTable final {
public:
    // allocator는 표의 저장소용이며 이 객체보다 오래 산다.
    explicit HlodBuilderTable(Allocator& allocator) noexcept;

    HlodBuilderTable(const HlodBuilderTable&) = delete;
    HlodBuilderTable& operator=(const HlodBuilderTable&) = delete;

    // builder는 Remove할 때까지 산다. 오류: 빈 이름 InvalidArgument, 그 이름이 이미 있음
    // AlreadyExists, 할당 실패(표는 그대로다).
    Result<void> Add(const HlodBuilder& builder) noexcept;
    // builder를 뺀다. 없으면 거짓이다.
    bool Remove(const HlodBuilder& builder) noexcept;

    // 이름이 같은 빌더다(대소문자를 가린다). 없으면 null이다. 다음 Remove까지 쓸 수 있다.
    const HlodBuilder* Find(StringView name) const noexcept;

    usize Size() const noexcept {
        return builders_.Size();
    }

private:
    Array<const HlodBuilder*> builders_;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::HlodBuilderTable, ROCKS_HLODBUILDINTERFACE_API)
