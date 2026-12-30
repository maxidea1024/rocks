namespace Rocks.Build;

/// <summary>
/// 동시에 도는 액션 수를 제한하는 자리다(<see cref="NativeBuildRequest.MaxParallelism"/>). 빈 자리는 먼저 기다린 순서로 주되, 뒤로 미룬
/// 액션(<c>deferred</c>)은 다른 액션이 하나도 기다리지 않을 때만 받는다. 공개 헤더 검사를 미뤄 실행 파일이 먼저 나오게 한다
/// (Docs/Design/BuildTargets 3.5절 BS1d). 사용 예:
/// <code>
/// var slots = new ActionSlots(request.MaxParallelism);
/// await slots.AcquireAsync(deferred: false, expected: false, cancellationToken);
/// try { /* 액션 하나를 돈다 */ } finally { slots.Release(); }
/// </code>
/// 액션이 끝나 다음 액션을 돌 수 있게 되어도 그 액션이 자리를 기다리기까지는 틈이 있다. 끝난 액션은 자리를 돌려주기 전에
/// <see cref="Expect"/>로 알려, 미룬 액션이 그 틈에 자리를 가져가지 않게 한다. 알린 수만큼 <c>expected: true</c>로 받거나
/// <see cref="Withdraw"/>로 거둬야 한다(남으면 미룬 액션이 자리를 받지 못한다).
/// 여러 스레드가 함께 부른다.
/// </summary>
/// <param name="count">자리 수다(1 이상).</param>
internal sealed class ActionSlots(int count)
{
    private readonly Lock gate = new();

    private readonly Queue<TaskCompletionSource> waiting = new();

    private readonly Queue<TaskCompletionSource> waitingDeferred = new();

    // 빈 자리 수다.
    private int free = count > 0 ? count : throw new ArgumentOutOfRangeException(nameof(count));

    // 곧 자리를 기다릴 액션 수다. 이만큼의 빈 자리는 미룬 액션에 주지 않는다.
    private int expectedCount;

    /// <summary>미루지 않은 액션 하나가 곧 자리를 기다린다고 알린다.</summary>
    public void Expect()
    {
        lock (gate)
        {
            ++expectedCount;
        }
    }

    /// <summary><see cref="Expect"/>로 알린 액션이 자리를 기다리지 않고 끝났다고 알린다(선행 액션 실패).</summary>
    public void Withdraw()
    {
        lock (gate)
        {
            --expectedCount;
            Dispatch();
        }
    }

    /// <summary>자리를 받을 때까지 기다린다. 받지 못하고 취소되면 <see cref="OperationCanceledException"/>이고 자리를 쓰지 않는다.</summary>
    /// <param name="deferred">뒤로 미룬 액션이면 true다.</param>
    /// <param name="expected"><see cref="Expect"/>로 알린 액션이면 true다. 취소되어도 알린 것은 거둔다.</param>
    /// <param name="cancellationToken">기다림을 멈추는 토큰이다.</param>
    public async Task AcquireAsync(bool deferred, bool expected, CancellationToken cancellationToken)
    {
        var waiter = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        bool cancelled = cancellationToken.IsCancellationRequested;
        lock (gate)
        {
            if (expected)
            {
                --expectedCount;
            }

            if (!cancelled)
            {
                (deferred ? waitingDeferred : waiting).Enqueue(waiter);
            }

            Dispatch();
        }

        if (cancelled)
        {
            throw new OperationCanceledException(cancellationToken);
        }

        using CancellationTokenRegistration registration = cancellationToken.Register(() => waiter.TrySetCanceled(cancellationToken));
        await waiter.Task;
    }

    /// <summary>받은 자리를 돌려준다. 기다리는 액션이 있으면 바로 넘겨준다.</summary>
    public void Release()
    {
        lock (gate)
        {
            ++free;
            Dispatch();
        }
    }

    // 빈 자리를 기다리는 액션에 준다(gate 안에서 부른다). 기다리다 취소된 액션은 자리를 받지 않으므로 건너뛴다.
    private void Dispatch()
    {
        while (free > 0 && (waiting.TryDequeue(out TaskCompletionSource? next) || (free > expectedCount && waitingDeferred.TryDequeue(out next))))
        {
            if (next.TrySetResult())
            {
                --free;
            }
        }
    }
}
