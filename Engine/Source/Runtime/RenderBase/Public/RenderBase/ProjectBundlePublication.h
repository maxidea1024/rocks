#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Platform/Sync.h>
#include <ShaderCore/ShaderFormatTypes.h>

// 렌더 lane이 채택한 Project 셰이더 집합의 묶음 id 게시다(Docs/Design/MaterialSystem 11.6절 MDS-3
// 세부, MDS6). EngineRenderResources가 Open·Project 교체·Retire 때 게시하고, 게임 lane의 장면
// 연결(RenderSceneConnection)이 엔진 기본 머티리얼의 묶음이 채택됐는지 본다 — 게임 lane은 렌더
// lane의 집합 교체를 직접 볼 수 없다.
//
// 사용 예(게임 lane):
//   const render::ProjectBundlePublication& published = host.ProjectBundles();
//   if (published.Source() == render::ProjectBundleSource::Provider &&
//       !published.Contains(defaultBundle)) {
//       return false;   // 기본 머티리얼 셰이더가 아직 컴파일 중이다
//   }
//
// 스레드: 모든 함수는 어느 스레드에서나 부르고 짧은 잠금만 잡는다.
namespace rocks::render {

// 게시한 Project 집합의 출처다.
enum class ProjectBundleSource : uint8 {
    // 렌더 lane이 아직 열지 않았거나 Retire했다.
    None,
    // 쿠킹 Project 라이브러리다(묶음이 바뀌지 않는다 — 집합이 없으면 빈 목록).
    Cooked,
    // 공급자 Project 라이브러리다(개발 실행 — 다시 만들기로 묶음이 바뀐다).
    Provider
};

ROCKS_RENDERBASE_API const char* ProjectBundleSourceName(ProjectBundleSource source) noexcept;

class ROCKS_RENDERBASE_API ProjectBundlePublication final {
public:
    // allocator는 묶음 목록 저장소이며 이 객체보다 오래 산다.
    explicit ProjectBundlePublication(Allocator& allocator) noexcept;
    ProjectBundlePublication(const ProjectBundlePublication&) = delete;
    ProjectBundlePublication& operator=(const ProjectBundlePublication&) = delete;

    // 게시를 바꾼다. bundleIds는 오름차순·중복 없음·0 없음이어야 하고 formatId는 형식 id 길이
    // 안이어야 하며 source는 None이 아니어야 한다(아니면 InvalidArgument — 게시는 그대로).
    // 할당 실패면 OutOfMemory이고 게시는 None이 된다(옛 목록을 남기지 않는다 — 기다리는 쪽이
    // 계속 기다린다). 성공·OutOfMemory 모두 세대가 오른다.
    Result<void> Publish(ProjectBundleSource source, StringView formatId,
                         Span<const uint64> bundleIds) noexcept;

    // None으로 되돌린다(세대가 오른다).
    void Clear() noexcept;

    ProjectBundleSource Source() const noexcept;

    // 게시 형식 id를 out에 NUL로 끝나게 복사한다(None이면 빈 문자열).
    void CopyFormatId(char (&out)[shader::MaxShaderFormatIdBytes]) const noexcept;

    bool Contains(uint64 bundleId) const noexcept;
    usize BundleCount() const noexcept;

    // 게시·Clear마다 1 오른다(처음 0).
    uint64 Generation() const noexcept;

private:
    mutable platform::Mutex gate_;
    Array<uint64> bundles_;
    char format_[shader::MaxShaderFormatIdBytes] = {};
    ProjectBundleSource source_ = ProjectBundleSource::None;
    uint64 generation_ = 0;
};

} // namespace rocks::render
