#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <HlodBuildInterface/HlodSourceConverter.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class TypeRegistry;

// Component 종류마다의 소스 변환이다(Docs/Design/Hlod 4.1절). HlodBuildInterface 모듈이 호스트
// 서비스로 올린다. 변환을 가진 모듈이 Startup에서 Add, Shutdown에서 Remove한다. 로더 스레드에서만
// 쓴다.
//
// 사용 예(변환을 가진 모듈):
//   if (auto added = table->Add(converter_); !added) { return added; }
// 사용 예(굽기):
//   auto converter = table->Find(types, componentType);
//   if (converter && converter.Value() != nullptr) {
//       auto source = converter.Value()->Convert(context, component, out);
//   }
class ROCKS_HLODBUILDINTERFACE_API HlodSourceTable final {
public:
    // allocator는 표의 저장소용이며 이 객체보다 오래 산다.
    explicit HlodSourceTable(Allocator& allocator) noexcept;

    HlodSourceTable(const HlodSourceTable&) = delete;
    HlodSourceTable& operator=(const HlodSourceTable&) = delete;

    // converter는 Remove할 때까지 산다. 오류: 빈 클래스 InvalidArgument, 그 클래스의 변환이 이미
    // 있음 AlreadyExists, 할당 실패(표는 그대로다).
    Result<void> Add(HlodSourceConverter& converter) noexcept;
    // converter를 뺀다. 없으면 거짓이다.
    bool Remove(const HlodSourceConverter& converter) noexcept;

    // type에서 기반 클래스로 올라가며 처음 만나는 변환이다. 없으면 null이다. 다음 Remove까지 쓸 수
    // 있다. 오류: type이나 기반 클래스가 types에 없음.
    Result<HlodSourceConverter*> Find(TypeRegistry& types, TypeId type) const noexcept;

    usize Size() const noexcept {
        return converters_.Size();
    }

private:
    HlodSourceConverter* FindExact(TypeId type) const noexcept;

    Array<HlodSourceConverter*> converters_;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::HlodSourceTable, ROCKS_HLODBUILDINTERFACE_API)
