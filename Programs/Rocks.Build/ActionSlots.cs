namespace Rocks.Build;

/// <summary>
/// 동시에 도는 액션 수를 제한하는 자리다(<see cref="NativeBuildRequest.MaxParallelism"/>). 빈 자리는 먼저 기다린 순서로 주되, 뒤로 미룬
/// 액션(<c>deferred</c>)은 다른 액션이 하나도 기다리지 않을 때만 받는다. 공개 헤더 검사를 미뤄 실행 파일이 먼저 나오게 한다
/// (Docs/Design/BuildTargets 3.5절 BS1d). 사용 예:
/// <code>
/// var slots = new ActionSlots(request.MaxParallelism);
/// await slots.AcquireAsync(deferred: false, cancellationToken);
/// try { /* 액션 하나를 돈다 */ } finally { slots.Release(); }
/// </code>
/// 여러 스레드가 함께 부른다.
/// </summary>
/// <param name="count">자리 수다(1 이상).</param>
internal sealed class ActionSlots(int count)
{
    private readonly Lock gate = new();

    private readonly Queue<TaskCompletionSource> waiting = new();

    private readonly Queue<TaskCompletionSource> waitingDeferred = new();

    // 빈 자리 수다. 0보다 크면 기다리는 액션이 없다(취소된 것만 남아 있을 수 있다).
    private int free = count > 0 ? count : throw new ArgumentOutOfRangeException(nameof(count));

    /// <summary>자리를 받을 때까지 기다린다. 받지 못하고 취소되면 <see cref="OperationCanceledException"/>이고 자리를 쓰지 않는다.</summary>
    public async Task AcquireAsync(bool deferred, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        TaskCompletionSource waiter;
        lock (gate)
        {
            if (free != 0)
            {
                --free;
                return;
            }

            waiter = new(TaskCreationOptions.RunContinuationsAsynchronously);
            (deferred ? waitingDeferred : waiting).Enqueue(waiter);
        }

        using CancellationTokenRegistration registration = cancellationToken.Register(() => waiter.TrySetCanceled(cancellationToken));
        await waiter.Task;
    }

    /// <summary>받은 자리를 돌려준다. 기다리는 액션이 있으면 바로 넘겨준다.</summary>
    public void Release()
    {
        lock (gate)
        {
            // 기다리다 취소된 액션은 자리를 받지 않으므로 건너뛴다.
            while (waiting.TryDequeue(out TaskCompletionSource? next) || waitingDeferred.TryDequeue(out next))
            {
                if (next.TrySetResult())
                {
                    return;
                }
            }

            ++free;
        }
    }
}
