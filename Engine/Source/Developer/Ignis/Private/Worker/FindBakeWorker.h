#pragma once

#include <Core/Text/StringView.h>

namespace rocks::bake_worker {

// FindBakeWorker가 찾은 경로를 두는 곳이다.
struct BakeWorkerPath {
    static constexpr usize Bytes = 1024;

    char text[Bytes] = {};
};

// 굽기 worker(IgnisWorker) 실행 파일의 경로다. given이 비어 있지 않으면 그대로 쓰고, 비어 있으면 이
// 실행 파일 옆에서 찾아 path에 적는다. 없으면 빈 글자다.
StringView FindBakeWorker(StringView given, BakeWorkerPath& path) noexcept;

} // namespace rocks::bake_worker
