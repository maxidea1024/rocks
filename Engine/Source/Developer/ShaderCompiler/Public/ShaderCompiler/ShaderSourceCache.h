#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <ShaderCompiler/ShaderSourceTree.h>

// 셰이더 원문 캐시다(Docs/Design/ShaderSystem 16.6절 SSD98, 16.10절 SSD123). 전처리기는 원문마다
// 파일 읽기, 해시, 정규화, 줄과 토큰 나누기를 한다. 이 캐시를 넘기면 같은 원문은 캐시가 살아 있는
// 동안 한 번만 한다. 컴파일 관리자가 Compile 한 번마다 하나를 만들어 모든 job의 전처리에
// 넘긴다(감시 재컴파일의 다음 Compile은 새 캐시라 바뀐 파일을 새로 읽는다).
//
// 사용 예:
//   ShaderSourceCache cache(tree, allocator);
//   PreprocessedShader shader(allocator);
//   auto done = PreprocessShader(tree, "/Engine/Private/Sample.rsf", defines, shader, {}, {},
//   &cache);
//
// 계약:
// - 여러 스레드가 동시에 써도 된다. 잠금 안에서 찾고, 없으면 잠금 밖에서 읽고 나눈 뒤 먼저 넣은
//   쪽을 쓴다(같은 원문을 동시에 읽으면 한쪽 결과를 버린다).
// - 실패(없는 파일, 크기 초과, 인코딩 오류)도 캐시한다.
// - 메모리 원문(생성 include)은 경로와 내용 해시로 찾는다. 해시는 부를 때마다 내용에서 계산하므로
// 같은
//   경로에 내용이 다른 원문이 섞이지 않는다.
// - 쥔 메모리가 cacheBytes를 넘으면 그 뒤로 읽는 원문은 넣지 않는다. 부른 전처리가 다 쓰고
// 돌려준다.
//   느려질 뿐 결과는 같다.
// - 돌려준 항목은 캐시가 살아 있는 동안 바뀌지 않는다.
// - tree는 캐시보다 오래 살아야 하고, 캐시가 사는 동안 Mount하지 않는다.
// - 할당자는 여러 스레드의 동시 할당·해제를 받아야 한다.
namespace rocks::shader {

namespace preprocess_detail {
// 나눈 원문과 이름 표(ShaderCompiler 안 전용 — ShaderLexedSource.h)다.
struct CachedSource;
class SymbolTable;
} // namespace preprocess_detail

// 원문 캐시가 쥐는 메모리의 상한(256 MiB)이다.
inline constexpr usize MaxShaderSourceCacheBytes = usize{256} * 1024 * 1024;

class ROCKS_SHADERCOMPILER_API ShaderSourceCache {
public:
    // fileBytes는 파일 하나의 크기 한도다. 이 캐시를 쓰는 전처리는 같은 한도여야 한다
    // (ShaderPreprocessLimits::fileBytes — 다르면 PreprocessShader가 InvalidArgument).
    ShaderSourceCache(const ShaderSourceTree& tree, Allocator& allocator,
                      usize fileBytes = MaxShaderSourceFileBytes,
                      usize cacheBytes = MaxShaderSourceCacheBytes) noexcept;
    ~ShaderSourceCache() noexcept;

    ShaderSourceCache(const ShaderSourceCache&) = delete;
    ShaderSourceCache& operator=(const ShaderSourceCache&) = delete;

    // 트리 파일 virtualPath의 원문이다. 할당이 실패하면 nullptr다. transient가 true면 캐시에 넣지
    // 않은 항목이라 부른 쪽이 다 쓰고 Release로 돌려준다.
    [[nodiscard]] const preprocess_detail::CachedSource* GetFile(StringView virtualPath,
                                                                 bool& transient) noexcept;

    // 메모리 원문 contents를 virtualPath의 원문으로 읽는다. 나머지는 GetFile과 같다.
    [[nodiscard]] const preprocess_detail::CachedSource*
    GetGenerated(StringView virtualPath, StringView contents, bool& transient) noexcept;

    // transient로 받은 항목을 돌려준다.
    void Release(const preprocess_detail::CachedSource* source) noexcept;

    // 이 캐시의 이름 표다(IsValid일 때만).
    [[nodiscard]] preprocess_detail::SymbolTable& Symbols() noexcept;

    // 만들기가 실패했는가(할당). 실패한 캐시로는 전처리할 수 없다(OutOfMemory).
    [[nodiscard]] bool IsValid() const noexcept;

    [[nodiscard]] const ShaderSourceTree& Tree() const noexcept {
        return tree_;
    }

    [[nodiscard]] usize FileBytes() const noexcept {
        return fileBytes_;
    }

    // 캐시한 항목 수다(시험용).
    [[nodiscard]] usize EntryCount() const noexcept;

    // 캐시한 항목이 쥔 메모리의 어림(byte)이다.
    [[nodiscard]] usize MemoryBytes() const noexcept;

private:
    struct State;

    preprocess_detail::CachedSource* Find(StringView key) const noexcept;
    const preprocess_detail::CachedSource* Add(preprocess_detail::CachedSource* made,
                                               bool& transient) noexcept;
    preprocess_detail::CachedSource* Make(StringView key, StringView virtualPath) noexcept;

    const ShaderSourceTree& tree_;
    Allocator& allocator_;
    usize fileBytes_ = 0;
    usize cacheBytes_ = 0;
    State* state_ = nullptr;
};

} // namespace rocks::shader
