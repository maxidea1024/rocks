#include <PlumeCompiler/PlumeCachedCompile.h>

#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"
#include "PlumeLiveConstantValuesRead.h"
#include <Core/Move.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Plume/PlumeCompiledFormat.h>
#include <PlumeCompiler/PlumeCompileMessageBytes.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeCompiler/PlumeLiveConstantValues.h>
#include <PlumeCompiler/PlumeSystemCompileKey.h>
#include <PlumeCompiler/PlumeSystemCompiler.h>

namespace rocks {

namespace {

bool CachedHasError(const Array<PlumeCompileMessage>& messages) noexcept {
    for (const PlumeCompileMessage& message : messages) {
        if (message.severity == PlumeCompileSeverity::Error) {
            return true;
        }
    }

    return false;
}

// 원소가 검사를 넘지 못했다. 캐시 원소면 Warning(다시 컴파일해 고친다), 방금 컴파일한 원소면
// 컴파일러 결함이라 Error다.
void CachedCorrupt(bool fromCache, const char* cause) noexcept {
    if (fromCache) {
        Log::Warning(LogPlumeCompiler, "Plume compile cache entry is corrupt: {Cause}", cause);
    } else {
        Log::Error(LogPlumeCompiler, "Plume compile result failed the cache read check: {Cause}",
                   cause);
    }
}

// 원소를 결과로 만든다: 메시지 byte 읽기 → 형식과 Error 맞춤 검사 → (캐시 원소면) 형식 전체 읽기
// 검사 → 요청 즉시 상수 값 입히기. 원소가 손상이면 로그와 거짓이다(result는 그대로).
Result<bool> CachedFinish(const PlumeSystemCompileRequest& request, PlumeCompileCacheEntry& entry,
                          bool fromCache, PlumeCachedCompile& result) noexcept {
    Array<PlumeCompileMessage> messages(detail::PlumeCompilerAllocator());
    if (auto read =
            ReadPlumeCompileMessages(entry.messages.View(), request.registry.Names(), messages);
        !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        CachedCorrupt(fromCache, "the message bytes failed the read check");
        return Result<bool>::Success(false);
    }

    // 성공한 컴파일만 형식이 있다.
    if (entry.format.IsEmpty() != CachedHasError(messages)) {
        CachedCorrupt(fromCache, "the format does not match the error messages");
        return Result<bool>::Success(false);
    }

    // 영속 저장소의 손상 원소가 같은 키로 계속 적중하지 않게 형식 전체를 읽어 본다(새 결과는
    // 쓰기가 이미 같은 읽기로 확인했다).
    PlumeCompiledSystemData data;
    const bool readWhole = fromCache && !entry.format.IsEmpty();
    if (readWhole) {
        if (auto read = ReadPlumeCompiledSystemData(entry.format.View(), data); !read) {
            if (read.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            CachedCorrupt(fromCache, "the format failed the read check");
            return Result<bool>::Success(false);
        }
    }

    if (!entry.format.IsEmpty()) {
        if (auto applied = detail::ApplyPlumeLiveConstantValuesRead(
                entry.format.View(), request.rapidIterationValues, readWhole ? &data : nullptr,
                messages);
            !applied) {
            if (applied.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            CachedCorrupt(fromCache, "the live constant values could not be applied");
            return Result<bool>::Success(false);
        }
    }

    result.succeeded = !CachedHasError(messages);
    if (!result.succeeded) {
        entry.format.Clear();
    }

    result.format = Move(entry.format);
    result.messages = Move(messages);
    return Result<bool>::Success(true);
}

} // namespace

PlumeCachedCompile::PlumeCachedCompile() noexcept
    : format(detail::PlumeCompilerAllocator()), messages(detail::PlumeCompilerAllocator()) {
}

Result<PlumeCachedCompile> CompilePlumeSystemCached(const PlumeSystemCompileRequest& request,
                                                    PlumeCompileCache& cache) noexcept {
    using CachedResult = Result<PlumeCachedCompile>;
    PlumeCachedCompile result;
    auto key = ComputePlumeSystemCompileKey(request);
    if (key) {
        result.key = key.Value();
    } else if (key.Error() == ErrorCode::OutOfMemory) {
        return CachedResult::Failure(ErrorCode::OutOfMemory);
    } else {
        Log::Warning(LogPlumeCompiler,
                     "Plume compile cache key failed: {Error}; compiling without the cache",
                     ErrorCodeName(key.Error()));
    }

    if (result.key) {
        auto found = cache.Find(*result.key);
        if (!found) {
            Log::Warning(LogPlumeCompiler, "Plume compile cache find failed: {Error}",
                         ErrorCodeName(found.Error()));
        } else if (found.Value().HasValue()) {
            auto finished = CachedFinish(request, *found.Value(), true, result);
            if (!finished) {
                return CachedResult::Failure(finished.Error());
            }

            if (finished.Value()) {
                result.hit = true;
                return CachedResult::Success(Move(result));
            }
        }
    }

    // 원소는 즉시 상수 값과 무관하게 만든다: rapidIteration이면 값이 키에 없으므로 값 없이
    // 컴파일하고(형식 값은 기본값, 값 메시지 없음) 값은 아래 CachedFinish가 입힌다.
    PlumeSystemCompileRequest valueFree = request;
    if (request.rapidIteration) {
        valueFree.rapidIterationValues = Span<const PlumeCompileConstant>();
    }

    auto compiled = CompilePlumeSystem(valueFree);
    if (!compiled) {
        return CachedResult::Failure(compiled.Error());
    }

    PlumeCompileCacheEntry entry;
    if (compiled.Value().succeeded) {
        if (auto written = WritePlumeCompiledSystemData(compiled.Value(), entry.format); !written) {
            return CachedResult::Failure(written.Error());
        }
    }

    if (auto written = WritePlumeCompileMessages(compiled.Value().messages.View(),
                                                 request.registry.Names(), entry.messages);
        !written) {
        return CachedResult::Failure(written.Error());
    }

    if (result.key) {
        if (auto stored = cache.Store(*result.key, entry); !stored) {
            Log::Warning(LogPlumeCompiler, "Plume compile cache store failed: {Error}",
                         ErrorCodeName(stored.Error()));
        }
    }

    auto finished = CachedFinish(request, entry, false, result);
    if (!finished) {
        return CachedResult::Failure(finished.Error());
    }

    // 방금 쓴 byte가 읽기 검사를 넘지 못하면 컴파일러 결함이다(로그는 CachedFinish가 남겼다).
    if (!finished.Value()) {
        return CachedResult::Failure(ErrorCode::InvalidArgument);
    }

    return CachedResult::Success(Move(result));
}

} // namespace rocks
