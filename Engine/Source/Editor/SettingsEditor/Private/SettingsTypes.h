#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/TypeRegistry.h>

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace rocks::editor {

// 설정 화면 전용 형식 등록부다(Docs/Design/RocksStrata 31장 STD138·세부 11). 프로세스 모듈 로더에
// 등록기(ModuleTypeRegistrations)를 붙여 시작한 모든 모듈의 형식(대리 클래스·모든 설정 struct)을
// 받는다. 로더는 Load 중 붙이기가 Fatal이므로 세션을 만들 때(첫 설정 패널 열기) 붙인다. 로더
// 스레드(셸 스레드) 전용이다.
//
// 수명: 로더보다 먼저 부순다. 소멸자가 떼고(Detach) 등록부를 닫는다 — 그 전에 이 등록부를 쓰는
// 세션(대리 Registry)을 먼저 부순다.
//
// 사용 예:
//   SettingsTypes types(allocator);
//   if (auto attached = types.Attach(*context.modules); !attached) { ... }
//   SettingsSession session(allocator, config, types.Types(), files, sections);
class SettingsTypes {
public:
    explicit SettingsTypes(Allocator& allocator) noexcept;
    ~SettingsTypes() noexcept;

    SettingsTypes(const SettingsTypes&) = delete;
    SettingsTypes& operator=(const SettingsTypes&) = delete;

    // 등록기를 loader에 붙이고 시작한 모듈의 형식을 몰아서 등록한다. 오류: 이미 붙음
    // AlreadyExists, 로더 report 실패(report.error — 비었으면 InvalidArgument, 기록한다).
    Result<void> Attach(ModuleLoader& loader) noexcept;

    TypeRegistry& Types() noexcept {
        return types_;
    }

private:
    TypeRegistry types_;
    ModuleTypeRegistrations registrations_;
    ModuleLoader* loader_ = nullptr;
};

} // namespace rocks::editor
