#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class SavedInstanceSource;
class TypeRegistry;

// 컴포넌트 타입마다 저장한 인스턴스를 내는 소스의 표다(Docs/Design/Ignis 14.8.11절).
// LevelAssetsEditor 모듈이 호스트 서비스로 올리고, 플러그인의 Developer 모듈이 Startup에서 Add,
// Shutdown에서 Remove한다. 조명 굽기를 여는 호스트가 꺼내 LightBakeRequest에 넣는다. 로더
// 스레드에서만 고치고, 고치는 동안 Find를 부르지 않는다.
//
// 사용 예(플러그인 모듈):
//   Result<void> Startup(ModuleStartContext& context) noexcept override {
//       registry_ = context.Services().Find<SavedInstanceSourceRegistry>();
//       return registry_ != nullptr ? registry_->Add(GeneratedType<MyCells>::Id(), source_)
//                                   : Result<void>::Failure(ErrorCode::NotFound);
//   }
//   void Shutdown() noexcept override { registry_->Remove(GeneratedType<MyCells>::Id()); }
class ROCKS_LEVELASSETSEDITOR_API SavedInstanceSourceRegistry final {
public:
    // allocator는 표의 저장소용이며 이 객체보다 오래 산다.
    explicit SavedInstanceSourceRegistry(Allocator& allocator) noexcept;

    SavedInstanceSourceRegistry(const SavedInstanceSourceRegistry&) = delete;
    SavedInstanceSourceRegistry& operator=(const SavedInstanceSourceRegistry&) = delete;

    // type과 그 파생 컴포넌트의 소스를 넣는다. source는 Remove할 때까지 산다. 오류: 빈 타입
    // InvalidArgument, 같은 타입 AlreadyExists, 할당 실패(표는 그대로다).
    Result<void> Add(TypeId type, const SavedInstanceSource& source) noexcept;

    // type의 소스를 뺀다. 없으면 거짓이다.
    bool Remove(TypeId type) noexcept;

    // type이나 가장 가까운 base의 소스다. 없으면 null이다. 오류: types가 모르는 타입이면 그 조회
    // 오류다.
    Result<const SavedInstanceSource*> Find(TypeRegistry& types, TypeId type) const noexcept;

    // 넣은 소스의 수다.
    usize Count() const noexcept {
        return rows_.Size();
    }

private:
    struct Row {
        TypeId type{};
        const SavedInstanceSource* source = nullptr;
    };

    Array<Row> rows_;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::SavedInstanceSourceRegistry, ROCKS_LEVELASSETSEDITOR_API)
