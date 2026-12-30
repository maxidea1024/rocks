#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorAssetSourceHost/EditorAssetSourceHostDesc.h>
#include <Object/ObjectAccessContext.h>

// 에셋 세션이 없는 호스트(Sandbox)를 위한 프로젝트 에셋 세션이다(Docs/Design/RocksStrata 39.3절 2,
// STD211). 타입 세션(에셋 타입 모듈 시작·등록기)·제품 hook 표·AssetService(색인)를 열고, 원천
// 호스트 desc에 넣을 칸을 접근자로 준다. 읽기만 한다: DB 잠금을 쥐지 않고 색인 캐시도 쓰지 않는다
// (AssetCommandlets OpenSession의 write 거짓과 같은 순서).
//
// 사용 예:
//   EditorAssetSourceProject project;
//   if (auto opened = project.Open(modules, "Programs/Sandbox/TestContent"); !opened) { ... }
//   desc.types = &project.Types();
//   desc.layout = &project.Layout();
//   ...
//   project.Close();   // 원천 호스트를 멈춘 뒤
//
// 수명: 원천 호스트보다 먼저 열고 나중에 닫는다. modules는 세션보다 오래 산다.
// 스레드: 연 스레드에서만 쓴다.
namespace rocks {

class AssetIndex;
class EditorPackageSet;
class ModuleLoader;
class NamePool;
class ObjectRegistry;
class ProjectLayout;
class TypeRegistry;

// 프로젝트 세션 에셋 Registry의 문맥이다(원천 문맥 EditorAssetSourceContext와 다르다).
inline constexpr ContextId EditorAssetSourceProjectContext{0x4544534F55524345ull, 2};

// 세션 여는 선택이다(기본값이 제품 세션 — 시험은 fixture 타입 모듈과 hook 등록을 준다).
struct EditorAssetSourceProjectOptions {
    // 시작할 에셋 타입 모듈 하나다(빌림 — 세션보다 오래 산다). 비면 에셋 타입 모듈 전부
    // (AssetTypeModules)다.
    StringView typeModule{};
    // 세션 hook 표에 거는 칸이다(registerHooks가 null이면 제품 hook RegisterProductTypeHooks).
    EditorAssetSourceHookSetup typeHooks{};
};

class ROCKS_EDITORASSETSOURCEHOST_API EditorAssetSourceProject final {
public:
    EditorAssetSourceProject() noexcept;
    // Close를 부른다.
    ~EditorAssetSourceProject();
    EditorAssetSourceProject(const EditorAssetSourceProject&) = delete;
    EditorAssetSourceProject& operator=(const EditorAssetSourceProject&) = delete;

    // projectDirectory(`*.rocksproject`가 있는 디렉터리)의 세션을 연다. 엔진 디렉터리는
    // FindEngineDirectory로 찾는다. 실패하면 Error 로그("The editor asset source project
    // '{Project}' could not open ({Error})")와 함께 잡은 것을 놓는다(다시 부를 수 있다).
    // 오류: 빈 디렉터리(엔진 전용)·이미 열림 InvalidArgument, 프로젝트 기술자 없음 NotFound, 엔진
    // 디렉터리 찾기·배치·타입 세션·hook 등록·색인 검색 오류, 할당 실패.
    Result<void> Open(ModuleLoader& modules, StringView projectDirectory,
                      const EditorAssetSourceProjectOptions& options = {}) noexcept;

    // 서비스 → hook → 타입 세션 순서로 닫는다(열지 않았으면 무동작).
    void Close() noexcept;

    bool IsOpen() const noexcept;

    // 아래 접근자는 연 동안만 부른다(아니면 platform::Fatal — 계약 위반).
    TypeRegistry& Types() noexcept;
    NamePool& Names() noexcept;
    const ProjectLayout& Layout() const noexcept;
    AssetIndex& Index() noexcept;
    // 세션이 에디터 패키지를 여는 집합이다. 에셋의 에디터 값을 읽는 도구(TerrainPackageLayers 등)에
    // 넘긴다. hook 테이블은 세션의 것이다. 세션은 DB 잠금을 쥐지 않으므로, 저장하려면 부르는 쪽이
    // AssetDatabaseLock으로 Layout()의 잠금을 쥐고 저장 함수에 넘긴다.
    EditorPackageSet& Packages() noexcept;
    // 설정 읽기 Registry·접근 문맥이다(세션 패키지 집합의 것).
    ObjectRegistry& ConfigRegistry() noexcept;
    ObjectAccessContext ConfigAccess() noexcept;

    // 구현 상태다(모듈 안에서만 정의를 본다).
    struct Impl;

private:
    UniquePtr<Impl> impl_;
};

} // namespace rocks
