// 디버거를 받는 process의 목록이다(Docs/Design/SparksDebugger.ko.md 6.4절). 어댑터를 `dap --list`로 한 번 실행해
// JSON을 읽는다. VS Code API를 쓰지 않는다.

import { execFile } from "child_process";

// 어댑터는 process마다 2초까지 기다린다. 답하지 않는 것이 여럿이어도 끝날 시간이다.
const ListTimeoutMilliseconds = 30000;

const ListMaximumBytes = 1024 * 1024;

export interface DebugProcess {
    readonly process: number;
    readonly project: string;
    // "Strata"나 "Game"이다.
    readonly kind: string;
    // 지금 붙을 수 없는 까닭이다.
    readonly problem?: string;
}

function isDebugProcess(value: unknown): value is DebugProcess {
    const entry = value as DebugProcess | null;
    return typeof entry === "object" && entry !== null && Number.isInteger(entry.process) && typeof entry.project === "string" &&
        typeof entry.kind === "string" && (entry.problem === undefined || typeof entry.problem === "string");
}

// 어댑터의 출력을 읽는다. 모양이 다르면 오류를 던진다.
export function parseProcesses(text: string): DebugProcess[] {
    const list: unknown = JSON.parse(text);
    if (!Array.isArray(list) || !list.every(isDebugProcess)) {
        throw new Error("The list of programs has an unknown form.");
    }

    return list;
}

// 지금 있는 process들이다. 어댑터가 실패하면 그 까닭을 던진다.
export function listProcesses(executable: string): Promise<DebugProcess[]> {
    return new Promise((resolve, reject) => {
        const options = { encoding: "utf8" as const, timeout: ListTimeoutMilliseconds, maxBuffer: ListMaximumBytes, windowsHide: true };
        execFile(executable, ["dap", "--list"], options, (error, output, problem) => {
            if (error !== null) {
                reject(new Error(problem.trim() || error.message));
                return;
            }

            try {
                resolve(parseProcesses(output));
            } catch (wrong) {
                reject(wrong as Error);
            }
        });
    });
}
