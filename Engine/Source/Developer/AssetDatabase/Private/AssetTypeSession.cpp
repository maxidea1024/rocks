#include <AssetDatabase/AssetTypeSession.h>

#include <ModuleLoader/ModuleLoader.h>

// 에셋 타입 등록 세션 구현이다(Docs/Design/RocksStrata 22장 STD42 — AssetCommandlets에서 옮김).
namespace rocks {

AssetTypeSession::AssetTypeSession(Allocator& allocator, ModuleLoader& modules, StringView module,
                                   NamePool* sharedNames) noexcept
    : modules_(&modules), module_(module.IsEmpty() ? AssetTypeModules[0] : module),
      defaultModules_(module.IsEmpty()), types_(allocator), registrations_(types_, allocator),
      names_(allocator), sharedNames_(sharedNames) {
}

AssetTypeSession::~AssetTypeSession() noexcept {
    if (attached_) {
        modules_->DetachTypeRegistrar(registrations_);
    }

    if (namesReady_) {
        (void)names_.Shutdown();
    }

    (void)types_.Shutdown();
}

Result<void> AssetTypeSession::Start() noexcept {
    // 기본은 타입 모듈 목록 전부다(실패하면 그 모듈 이름을 남긴다).
    const Span<const StringView> list = defaultModules_ ? Span<const StringView>(AssetTypeModules)
                                                        : Span<const StringView>(&module_, 1);
    for (StringView name : list) {
        if (auto loaded = modules_->Load(name); !loaded.IsOk()) {
            module_ = name;
            return Result<void>::Failure(loaded.error != ErrorCode::None ? loaded.error
                                                                         : ErrorCode::Unsupported);
        }
    }

    // 프로젝트가 켠 플러그인의 Runtime 모듈이다(53.7.5절 6항 b). 실행 파일에 없는 모듈은 로더 표에
    // 없어 NotFound다.
    for (StringView name : extraModules_) {
        if (auto loaded = modules_->Load(name); !loaded.IsOk()) {
            module_ = name;
            const ErrorCode error = loaded.code == ModuleLoadCode::NotFound ? ErrorCode::NotFound
                                    : loaded.error != ErrorCode::None       ? loaded.error
                                                                      : ErrorCode::Unsupported;
            return Result<void>::Failure(error);
        }
    }

    if (auto attached = modules_->AttachTypeRegistrar(registrations_); !attached.IsOk()) {
        return Result<void>::Failure(attached.error != ErrorCode::None ? attached.error
                                                                       : ErrorCode::Unsupported);
    }

    attached_ = true;
    // 바깥 pool은 소유자가 열었다(SN1a — 닫힌 pool은 계약 위반이다).
    if (sharedNames_ != nullptr) {
        return sharedNames_->Stats().accepting ? Result<void>::Success()
                                               : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = names_.Initialize(); !ready) {
        return ready;
    }

    namesReady_ = true;
    return Result<void>::Success();
}

} // namespace rocks
